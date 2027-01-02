// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone (task NUI1).
// ---- task NB, recording (alengine 0.12) ----------------------------------------------------------------
static int64_t steadyNs() { return (int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static bool recPushEv(int kind, uint64_t at, double beat, uint64_t early = ~0ull) {   // the input's thread (or the command thread once the input has stopped)
    const uint64_t w = E.evW.load(std::memory_order_relaxed);
    if (w - E.evR.load(std::memory_order_acquire) >= 64) return false;
    E.recEv[w % 64].kind = kind; E.recEv[w % 64].at = at; E.recEv[w % 64].beat = beat; E.recEv[w % 64].early = early;
    E.evW.store(w + 1, std::memory_order_release); return true;
}
// the input's thread: a meter, and while armed and playing every frame into the ring
// task CXR (alengine 1.57): the monitoring input at the output's rate when the two differ. Input's thread only; no allocation.
struct CxrRs {
    static constexpr int TAPS = 16, HALF = 8, PH = 256, CAP = 16384 + 64;
    double ratio = 0, pos = HALF - 1; int n = 0; float tab[(PH + 1) * TAPS] = {}; float buf[Eng::MONS][CAP] = {};
    void make(double r) {   // r = input rate / output rate
        ratio = r; pos = HALF - 1; n = 0; for (auto& b : buf) std::fill(b, b + CAP, 0.f);
        const double fc = std::min(1.0, 1.0 / r) * 0.94;   // of the input's Nyquist
        for (int p = 0; p <= PH; p++) {
            const double f = (double)p / PH; double sum = 0; float* t = tab + (size_t)p * TAPS;
            for (int k = 0; k < TAPS; k++) {
                const double x = (k - (HALF - 1)) - f, w = std::fabs(x) >= HALF ? 0.0 : 0.42 + 0.5 * std::cos(3.141592653589793 * x / HALF) + 0.08 * std::cos(2 * 3.141592653589793 * x / HALF);
                const double sx = x == 0 ? 1.0 : std::sin(3.141592653589793 * fc * x) / (3.141592653589793 * fc * x);
                t[k] = (float)(fc * sx * w); sum += t[k];
            }
            if (sum != 0) for (int k = 0; k < TAPS; k++) t[k] = (float)(t[k] / sum);   // unity gain at DC
        }
    }
} gCxr;
std::atomic<uint64_t> gCxrFrames{0}; std::atomic<bool> gCxrReset{true};
// returns false when the ring has no room (the frames are dropped, as without conversion)
static bool cxrPush(const float* const* in, int C, int frames, double ratio) {
    CxrRs& R = gCxr; const int M = Eng::MONS;
    if (gCxrReset.exchange(false, std::memory_order_acq_rel) || std::fabs(R.ratio - ratio) > 1e-9) R.make(ratio);
    if (R.n + frames > CxrRs::CAP) { R.n = 0; R.pos = CxrRs::HALF - 1; }   // cannot happen with the HAL's buffers; start over
    for (int c = 0; c < M; c++) { float* b = R.buf[c] + R.n; if (c < C) std::memcpy(b, in[c], sizeof(float) * (size_t)frames); else std::fill(b, b + frames, 0.f); }
    R.n += frames;
    const uint64_t w0 = E.monW.load(std::memory_order_relaxed), r = E.monR.load(std::memory_order_acquire);
    const int est = (int)std::ceil(frames / ratio) + 2;
    bool room = w0 - r + (uint64_t)est <= Eng::MONCAP; uint64_t w = w0;
    while ((int)R.pos + CxrRs::HALF < R.n) {
        const int i0 = (int)R.pos; const double fr = (R.pos - i0) * CxrRs::PH; const int p = (int)fr; const float a = (float)(fr - p);
        const float* t0 = R.tab + (size_t)p * CxrRs::TAPS; const float* t1 = t0 + CxrRs::TAPS;
        if (room) {
            float* d = E.monRing.data() + (w % Eng::MONCAP) * M;
            for (int c = 0; c < M; c++) {
                if (c >= C) { d[c] = 0.f; continue; }
                const float* x = R.buf[c] + i0 - (CxrRs::HALF - 1); float s = 0.f;
                for (int k = 0; k < CxrRs::TAPS; k++) s += x[k] * (t0[k] + a * (t1[k] - t0[k]));
                d[c] = s;
            }
            w++;
        }
        R.pos += R.ratio;
    }
    const int keep0 = (int)R.pos - (CxrRs::HALF - 1);   // the oldest frame still needed
    if (keep0 > 0) { for (int c = 0; c < M; c++) std::memmove(R.buf[c], R.buf[c] + keep0, sizeof(float) * (size_t)(R.n - keep0)); R.n -= keep0; R.pos -= keep0; }
    if (room) { E.monW.store(w, std::memory_order_release); gCxrFrames.fetch_add(w - w0, std::memory_order_relaxed); }
    return room;
}
// task RECB: the sound buffer (retro) can listen to the input: which device it wants, and whether that one is open now
static bool inCard();   // low_buffer.inc
static std::atomic<double> gRecRate{0};   // the rate the files of the take are written for
static std::string gInUid, gRetroUid; static std::atomic<bool> gRetroIn{false}; static std::atomic<int> gRetroC0{0}, gRetroC1{1};
static bool gRecOpened = false;   // record opened the input itself: its end closes it
static al::EarlyRing gEar; static bool gEarWant = false; static std::string gEarUid;   // sound from before Record (early.inc): the app wants it, from this device
static bool retroInput() { return NPR.from.load() == 1 && NPR.sec() > 0; }
// task NTE: Sing to notes hears the input ({"cmd":"hear"}): the input's thread writes a mono ring with the song's beat at each
// buffer's first sample (NAN while it stands still, placed as a take's beat below), hearTake() reads it. No lock, no allocation.
struct HearRing {
    static constexpr uint64_t N = 1 << 17, B = 1024;
    std::atomic<bool> on{false}; std::vector<float> x; struct Blk { int n = 0; double beat = 0; } blk[B];
    std::atomic<uint64_t> w{0}, r{0}, bw{0}, br{0};
    void push(const float* const* in, int ch, int n, double beat) {
        const uint64_t W = w.load(std::memory_order_relaxed), K = bw.load(std::memory_order_relaxed);
        if (ch < 1 || W - r.load(std::memory_order_acquire) + (uint64_t)n > N || K - br.load(std::memory_order_acquire) >= B) return;   // nobody reads: dropped
        const float* a = in[0]; const float* b = ch > 1 ? in[1] : in[0];
        for (int i = 0; i < n; i++) x[(W + (uint64_t)i) % N] = 0.5f * (a[i] + b[i]);
        blk[K % B] = {n, beat};
        w.store(W + (uint64_t)n, std::memory_order_release); bw.store(K + 1, std::memory_order_release);
    }
} gHear;
// how long ago the input's samples were played, in its frames
static al::link::NetIn NETIN;                                       // sound from the network as an input (mix/np_link_audio.h)
static double inLate() { return NETIN.on() ? NETIN.lateFrames() : (double)E.input.latencyFrames; }
static std::atomic<uint64_t> gInputEpoch{0};
static std::atomic<bool> gRoomOpened{false};   // the input was opened for a room measurement
static void inStop() { gInputEpoch.fetch_add(1); HG.physicalInput.store(false, std::memory_order_release); NETIN.stop(); E.input.stop(); }
static void onInput(void*, const float* const* in, int ch, int frames) {
    AL_RT_SCOPE;
    const int64_t nowNs = steadyNs();
    if (E.inHoldNs.load(std::memory_order_relaxed) > nowNs) return;   // alengine 0.16: a test holds the input back (a stall)
    const int64_t lastNs = E.inLastNs.exchange(nowNs);
    NPX.in(in, ch, frames, nowNs);   // the delay measurement listens
    KEYD.in(in, ch, frames, nowNs);
    NPW.in(in, ch, frames);   // and the room correction's
    SWT.in(in, ch, frames);   // the microphone that listens along
    NPK.in(in, ch, frames);   // and the lining up of several cards
    if (LTC.follow.load(std::memory_order_relaxed)) ltcHear(in, ch, frames, nowNs, E.input.rate, inLate());   // audio time code
    if (NPK.calibrating.load(std::memory_order_relaxed)) return;   // keep the probe out of input monitoring and Capture
    float pk = E.inPeak.load(std::memory_order_relaxed);
    for (int c = 0; c < ch && c < 8; c++) for (int i = 0; i < frames; i++) { const float a = std::fabs(in[c][i]); if (a > pk) pk = a; }
    E.inPeak.store(pk, std::memory_order_relaxed);
    if (E.monWant.load(std::memory_order_relaxed)) {   // alengine 0.17: input monitoring
        outb::hub().heard(E.monW.load(std::memory_order_relaxed), frames, nowNs, E.rate.load(std::memory_order_relaxed));
        const int C = std::min(ch, E.monCh.load(std::memory_order_relaxed)), M = Eng::MONS; const uint64_t w = E.monW.load(std::memory_order_relaxed), r = E.monR.load(std::memory_order_acquire);
        const double ir = E.input.rate, orr = E.rate.load(std::memory_order_relaxed); const bool net = NETIN.on(); const float* const* heard = in;
        const float* const* in = net ? NETIN.live() : heard;   // the network's sound for these tracks comes ahead of what is recorded
        if (ir > 0 && orr > 0 && std::fabs(ir - orr) > 0.5) { if (!cxrPush(in, C, frames, ir / orr)) E.monDrop += (uint64_t)frames; }   // task CXR: another rate
        else if (w - r + (uint64_t)frames > Eng::MONCAP) E.monDrop += (uint64_t)frames;
        else {
            for (int i = 0; i < frames; i++) { float* d = E.monRing.data() + ((w + (uint64_t)i) % Eng::MONCAP) * M; for (int c = 0; c < M; c++) d[c] = c < C ? in[c][i] : 0.f; }
            E.monW.store(w + (uint64_t)frames, std::memory_order_release);
        }
    }
    if (ch > 0 && gRetroIn.load(std::memory_order_relaxed)) {   // task RECB: Capture's sound buffer on the input
        const int c0 = std::min(gRetroC0.load(std::memory_order_relaxed), ch - 1), c1 = gRetroC1.load(std::memory_order_relaxed);
        const long long pb = E.outPub.load(); double bt = NAN;
        if (E.playing.load() && E.source.load() == 4 && pb >= 0 && E.outFpb.load() > 0) {   // as a take's beat below, at this buffer's end
            const double k = E.input.rate > 0 ? E.rate.load() / E.input.rate : 1.0;
            bt = ((double)pb + (double)(steadyNs() - E.outPubNs.load()) * 1e-9 * E.rate.load() - E.outLat.load() - inLate() * k + frames * k - gRecOffMs.load() * 1e-3 * E.rate.load() - E.graphLead.load()) / E.outFpb.load();
        }
        NPR.feed(1, in[c0], in[c1 < ch ? c1 : c0], frames, bt);
    }
    const long long pub = E.outPub.load();
    uint64_t early = ~0ull;
    if (gEar.on.load(std::memory_order_relaxed)) {   // sound from before Record
        double bt = NAN;
        if (E.playing.load() && E.source.load() == 4 && pub >= 0 && E.seekReq.load() < 0 && E.outFpb.load() > 0) {   // as a take's beat below, at this buffer's end
            const double k = E.input.rate > 0 ? E.rate.load() / E.input.rate : 1.0;
            bt = ((double)pub + (double)(nowNs - E.outPubNs.load()) * 1e-9 * E.rate.load() - E.outLat.load() - inLate() * k + frames * k - gRecOffMs.load() * 1e-3 * E.rate.load() - E.graphLead.load()) / E.outFpb.load();
        }
        gEar.push(in, ch, frames, bt, nowNs); early = gEar.w.load(std::memory_order_relaxed) - (uint64_t)frames;
    }
    if (gHear.on.load(std::memory_order_acquire)) {
        double bt = NAN;
        if (E.playing.load() && E.source.load() == 4 && pub >= 0 && E.seekReq.load() < 0 && E.outFpb.load() > 0) {
            const double k = E.input.rate > 0 ? E.rate.load() / E.input.rate : 1.0;
            bt = ((double)pub + (double)(nowNs - E.outPubNs.load()) * 1e-9 * E.rate.load() - E.outLat.load() - inLate() * k - E.graphLead.load()) / E.outFpb.load();
        }
        gHear.push(in, ch, frames, bt);
    }
    // alengine 0.15: a take starts only once the device has taken the play's seek (seekReq consumed, outPub fresh); a
    // stale outPub from an earlier play (stopped by an export or a reload, not by the callback) placed takes 30 beats late
    const bool want = E.recArmed.load() && std::fabs(E.input.rate - gRecRate.load(std::memory_order_relaxed)) < 0.5 && E.playing.load() && E.source.load() == 4 && pub >= 0 && E.seekReq.load() < 0 && !exporting() && E.inCap > 0 && (!NETIN.on() || NETIN.ready());
    if (!want) { if (E.recOn.load() && recPushEv(2, E.inW.load(std::memory_order_relaxed), 0)) E.recOn = false; return; }
    uint64_t w = E.inW.load(std::memory_order_relaxed); const uint64_t r = E.inR.load(std::memory_order_acquire), over = E.inOverruns.load(std::memory_order_relaxed);
    // What is lost (the writer fell 4 s behind, the input was silent for longer than the ring holds) ends the take, and what comes
    // after it is a take of its own at its own beat: put behind what was lost, all of it would play too early
    const bool lost = over != E.recOver0.load(std::memory_order_relaxed);
    if (w - r + (uint64_t)frames > E.inCap || (lost && w - r > E.inCap / 2)) {
        if (!lost) E.recDisk++;
        if (E.recOn.load() && recPushEv(2, w, 0)) E.recOn = false;
        E.inOverruns += (uint64_t)frames; return;
    }
    if (E.recOn.load()) {   // alengine 0.16: the input stopped calling for a while (more than 4 buffers): silence for the gap, so what follows stays in place
        const double gap = lastNs > 0 ? (double)(nowNs - lastNs) * 1e-9 * E.input.rate - frames : 0;
        if (gap > 4.0 * frames) {
            const uint64_t g = (uint64_t)std::min(gap, 1e12); const int C0 = E.inCh;
            if (g <= E.inCap / 2 && w - r + g + (uint64_t)frames <= E.inCap) { for (uint64_t i = 0; i < g; i++) { float* d = E.inRing.data() + ((w + i) % E.inCap) * (size_t)C0; for (int c = 0; c < C0; c++) d[c] = 0.f; } w += g; E.inGapFill += (int64_t)g; }
            else if (recPushEv(2, w, 0)) E.recOn = false;
        }
    }
    if (!E.recOn.load()) {
        // the graph frame the device takes now, less the way out (output latency) and the way in (input latency, this
        // buffer included): the frame that was heard when this buffer's first sample came in; less the lead: the beat
        const double nowFrame = (double)pub + (double)(steadyNs() - E.outPubNs.load()) * 1e-9 * E.rate.load();
        const double f0 = nowFrame - E.outLat.load() - inLate() * (E.input.rate > 0 ? E.rate.load() / E.input.rate : 1.0) - gRecOffMs.load() * 1e-3 * E.rate.load() - E.graphLead.load();
        if (!recPushEv(1, w, f0 / E.outFpb.load(), early)) { E.inOverruns += (uint64_t)frames; return; }
        E.recOn = true;
    }
    E.recOver0.store(over, std::memory_order_relaxed);
    const int C = E.inCh;
    for (int i = 0; i < frames; i++) { float* d = E.inRing.data() + ((w + (uint64_t)i) % E.inCap) * (size_t)C; for (int c = 0; c < C; c++) d[c] = c < ch ? in[c][i] : 0.f; }
    E.inW.store(w + (uint64_t)frames, std::memory_order_release);
}
// a 32-bit float stereo WAV written as it comes; the sizes are filled in when it closes
struct RecFile { FILE* f = nullptr; std::string path, id, name; int c0 = 0, c1 = 0, n = 0; uint64_t frames = 0, pre = 0; double beat = 0; float bpk = 0; int bn = 0; uint64_t b0 = 0, bDone = 0; std::string pk; bool bad = false; };
// alengine 0.16 (R1): the sidecar that lets the shell put back a take after a crash
static void recSide(const RecFile& f, uint32_t sr, bool open, RecSync* sync = nullptr) {
    FILE* j = fopen((f.path.substr(0, f.path.size() - 4) + ".json").c_str(), "wb"); if (!j) return;
    std::string proj; { std::lock_guard<std::mutex> g(E.recM); proj = E.recProject; }
    const std::string t = "{\"id\":" + jstr(f.id) + ",\"name\":" + jstr(f.name) + ",\"project\":" + jstr(proj) + ",\"wav\":" + jstr(f.path) + ",\"beat\":" + jnum(f.beat) + ",\"rate\":" + std::to_string(sr) + ",\"take\":" + std::to_string(f.n) + ",\"open\":" + (open ? "true" : "false") + ",\"frames\":" + std::to_string(f.frames) + ",\"pre\":" + std::to_string(f.pre) + ",\"time\":" + std::to_string((long long)time(nullptr)) + "}\n";
    fwrite(t.data(), 1, t.size(), j); fflush(j); if (sync) sync->once(j); fclose(j);
}
static void recHeader(FILE* f, uint32_t sr, uint64_t frames) {   // over 4 GB it says so in the room it kept (wav64.h)
    uint8_t h[al::wav64::kRoom]; const size_t n = al::wav64::head(h, sr, 2, frames, true);
    fseek(f, 0, SEEK_SET); fwrite(h, 1, n, f); fseek(f, 0, SEEK_END);
}
// a take's writer: the sound from before the take goes into the file first; f.pre says how much. A silent beginning stays out.
static void recEarlyWrite(RecFile& f, uint64_t end) {
    std::lock_guard<std::mutex> l(gEar.m);
    std::vector<float> st; const size_t n = gEar.before(end, f.c0, f.c1, st); size_t a = 0;
    while (a < n && std::fabs(st[2 * a]) < 1e-4f && std::fabs(st[2 * a + 1]) < 1e-4f) a++;
    if ((double)(n - a) < 0.02 * gEar.rate) return;
    if (fwrite(st.data() + 2 * a, sizeof(float), 2 * (n - a), f.f) != 2 * (n - a) && !f.bad) { f.bad = true; E.recDisk++; }
    f.pre = f.frames = n - a;
}
// {"cmd":"record","now":true} (alengine 1.80): what is recorded so far is on the disk, as valid files, and the answer lists it as the
// end of the recording would. The writer does it between two pieces, so the files are never read half written.
static std::atomic<int> gRecAsk{0}, gRecTold{0}; static std::string gRecNow;   // gRecNow: under E.recM
static std::atomic<int> gRecSlowMs{0};
static void recWriter() {
    RecSync sync;
    std::vector<RecFile> open; std::vector<float> st; bool firstTake = true; uint64_t dropBase = E.stream.overloads.load();
    const uint32_t sr = (uint32_t)std::llround(E.input.rate > 0 ? E.input.rate : E.rate.load());
    auto lastSay = std::chrono::steady_clock::now(), lastHdr = lastSay, lastRate = lastSay; uint64_t stallFlag = 0;
    const double cardRate = inCard() ? deviceRate(E.input.dev) : 0;
    static const char* HX = "0123456789abcdef";
    auto sayRec = [&](bool force) {   // alengine 0.16: new peak blocks and the counters, about 25 times a second
        const auto now = std::chrono::steady_clock::now();
        if (!force && std::chrono::duration<double>(now - lastSay).count() < 0.04) return;
        lastSay = now;
        std::string t; bool any = false;
        for (auto& f : open) { if (f.pk.empty() && !force) continue; t += std::string(any ? "," : "") + "{\"id\":" + jstr(f.id) + ",\"n\":" + std::to_string(f.n) + ",\"beat\":" + jnum(f.beat) + ",\"rate\":" + std::to_string(sr) + ",\"b0\":" + std::to_string(f.b0) + ",\"pk\":\"" + f.pk + "\"}"; any = true; f.b0 = f.bDone; f.pk.clear(); }
        if (!any && !force) return;
        say("{\"ev\":\"rec\",\"takes\":[" + t + "],\"drop\":" + std::to_string(E.recDrop.load()) + ",\"disk\":" + std::to_string(E.recDisk.load()) + ",\"stall\":" + std::to_string(E.recStall.load()) + ",\"input\":" + std::to_string(E.recInLost.load()) + ",\"frames\":" + std::to_string(E.recFrames.load()) + "}");
    };
    auto closeAll = [&] {
        sayRec(true);
        for (auto& f : open) {
            if (!f.f) continue;
            recHeader(f.f, sr, f.frames); if (fflush(f.f) != 0 || ferror(f.f)) E.recDisk++; fclose(f.f); recSide(f, sr, false);
            std::lock_guard<std::mutex> g(E.recM);
            E.takesJson += std::string(E.takesJson.empty() ? "" : ",") + "{\"id\":" + jstr(f.id) + ",\"path\":" + jstr(f.path) + ",\"beat\":" + jnum(f.beat) + ",\"frames\":" + std::to_string(f.frames) + ",\"pre\":" + std::to_string(f.pre) + ",\"rate\":" + std::to_string(sr) + "}";
            E.takesDone++;
        }
        sync.done();
        open.clear();
    };
    for (;;) {
        const bool running = E.recRun.load();
        if (const int ms = gRecSlowMs.exchange(0)) std::this_thread::sleep_for(std::chrono::milliseconds(ms));   // tests only: a disk that hangs
        const uint64_t w = E.inW.load(std::memory_order_acquire);
        uint64_t r = E.inR.load(std::memory_order_relaxed);
        for (;;) {
            const bool hasEv = E.evR.load(std::memory_order_relaxed) < E.evW.load(std::memory_order_acquire);
            Eng::RecEv ev; if (hasEv) ev = E.recEv[E.evR.load(std::memory_order_relaxed) % 64];
            const uint64_t upto = hasEv && ev.at < w ? std::max(ev.at, r) : w;
            if (upto > r && !open.empty()) {
                const size_t n = (size_t)(upto - r); st.resize(n * 2);
                for (auto& f : open) {
                    for (size_t i = 0; i < n; i++) { const float* d = E.inRing.data() + ((r + i) % E.inCap) * (size_t)E.inCh; st[2 * i] = d[f.c0]; st[2 * i + 1] = d[f.c1]; }
                    if (f.f && fwrite(st.data(), sizeof(float), n * 2, f.f) != n * 2 && !f.bad) { f.bad = true; E.recDisk++; }
                    for (size_t i = 0; i < n; i++) {   // peak blocks of 256 frames
                        const float a = std::max(std::fabs(st[2 * i]), std::fabs(st[2 * i + 1])); if (a > f.bpk) f.bpk = a;
                        if (++f.bn == 256) { const int q = (int)std::lround(std::min(1.f, f.bpk) * 255.f); f.pk += HX[q >> 4]; f.pk += HX[q & 15]; f.bpk = 0; f.bn = 0; f.bDone++; }
                    }
                    f.frames += n;
                }
                E.recFrames += n;
            }
            r = upto; E.inR.store(r, std::memory_order_release);
            if (!hasEv || ev.at > r) break;
            if (ev.kind == 1) {
                closeAll();
                std::vector<Eng::RecTrack> tr; std::string dir; int n; bool early;
                { std::lock_guard<std::mutex> g(E.recM); early = firstTake && ev.early != ~0ull; firstTake = false; tr = E.recTracks; dir = E.recDir; n = ++E.takeN; }
                dropBase = E.stream.overloads.load();   // dropouts count from the take's start (the counters run from record on)
                for (auto& t : tr) {
                    RecFile f; f.id = t.id; f.name = t.name; f.n = n; f.c0 = t.c0; f.c1 = t.c1; f.beat = ev.beat;
                    std::string safe; for (char c : t.id) safe += (isalnum((unsigned char)c) || c == '-' || c == '_') ? c : '_';
                    f.path = al::freshWav(dir + "/take-" + std::to_string(n) + "-" + safe);
                    f.f = fopen(f.path.c_str(), "wb");
                    if (f.f) recHeader(f.f, sr, 0); else E.recDisk++;
                    if (f.f && early && t.early) recEarlyWrite(f, ev.early);
                    recSide(f, sr, true, &sync);
                    if (f.f) sync.add(f.f, dir);
                    open.push_back(f);
                }
            } else closeAll();
            E.evR.store(E.evR.load(std::memory_order_relaxed) + 1, std::memory_order_release);
        }
        if (const int ask = gRecAsk.load(std::memory_order_acquire); ask != gRecTold.load(std::memory_order_relaxed)) {
            std::string t;
            for (auto& f : open) if (f.f) { recHeader(f.f, sr, f.frames); if (fflush(f.f) != 0 && !f.bad) { f.bad = true; E.recDisk++; }
                t += std::string(t.empty() ? "" : ",") + "{\"id\":" + jstr(f.id) + ",\"path\":" + jstr(f.path) + ",\"beat\":" + jnum(f.beat) + ",\"frames\":" + std::to_string(f.frames) + ",\"pre\":" + std::to_string(f.pre) + ",\"rate\":" + std::to_string(sr) + "}"; }
            { std::lock_guard<std::mutex> g(E.recM); gRecNow = t; }
            gRecTold.store(ask, std::memory_order_release);
        }
        if (!running && E.evR.load() >= E.evW.load() && E.inR.load() >= E.inW.load()) break;
        if (!open.empty()) {   // alengine 0.16: R7 counters, R1 a valid file on disk every second
            const uint64_t ov = E.stream.overloads.load(); if (ov > dropBase) { E.recDrop += ov - dropBase; dropBase = ov; }
            const int64_t li = E.inLastNs.load(), nowNs = steadyNs();
            const bool want = E.recArmed.load() && E.playing.load() && E.source.load() == 4 && E.inOn.load();
            if (want && li > 0 && nowNs - li > 1000000000LL) {
                if (!stallFlag) { stallFlag = 1; const DeviceInfo di = deviceInfo(E.input.dev); if (di.name.empty() && di.uid.empty()) E.recInLost++; else E.recStall++; }
            } else stallFlag = 0;
            const auto now = std::chrono::steady_clock::now();
            if (E.recArmed.load() && std::chrono::duration<double>(now - lastRate).count() >= 0.2) {   // the card runs at another rate now: the take ends here, what follows would play at the wrong pitch
                lastRate = now;
                if (std::fabs(E.input.rate - gRecRate.load()) > 0.5 || (cardRate > 0 && inCard() && [&] { const double r = deviceRate(E.input.dev); return r > 0 && std::fabs(r - cardRate) > 0.5; }())) { E.recArmed = false; E.recInLost++; }
            }
            if (std::chrono::duration<double>(now - lastHdr).count() >= 1.0) { lastHdr = now; for (auto& f : open) if (f.f) { recHeader(f.f, sr, f.frames); if (fflush(f.f) != 0 && !f.bad) { f.bad = true; E.recDisk++; } } }
            sayRec(false);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    closeAll();
}
static void inputIdle();
// what waits between the network input and the speakers, in seconds: the samples that listening tracks have in hand, and the output
static double netAhead() {
    const double rate = E.rate.load(); if (!(rate > 0)) return 0;
    if (E.monLive.load() && !E.monPrimed) return -1;                       // nobody takes from it now, as while Play waits for the bar: what was measured before stays
    const int64_t last = E.cbAtNs.load(std::memory_order_relaxed);         // when the last callback came
    const double since = last ? std::max(0.0, std::min(0.2, (double)(steadyNs() - last) * 1e-9)) : 0;
    const double fill = E.monLive.load() ? (double)(E.monW.load() - E.monR.load()) : 0;
    return fill / rate + E.cbFrames.load() / rate - since + (E.outLat.load() + E.graphLead.load()) / rate;
}
static bool netStart(std::string& err) {
    if (!NETIN.start(&LNK, E.rate.load() > 0 ? E.rate.load() : 48000, netAhead, [] { return E.recOn.load(); }, onInput, err)) return false;
    E.input.dev = 0; E.input.channels = al::link::NetIn::CH; E.input.rate = NETIN.rate(); E.input.latencyFrames = 0; return true;
}
static std::string inUid() { return !E.inOn.load() ? "" : inCard() ? deviceInfo(E.input.dev).uid : gInUid; }   // the input that is open
// does m name another input than the one that is open? "uid":"" is the computer's default
static bool otherInput(const Msg& m) {
    if (!E.inOn.load() || !m.has("uid")) return false;
    const std::string u = m.str("uid"); if (!u.empty() && u == gInUid) return false;
    if (u == "link" || u == "computer" || !inCard()) return u != gInUid;
    if (al::daw::owns(E.dev) && al::daw::owns(E.input.dev)) return false;   // the DAW is the card: its audio is the input
    return (u.empty() ? defaultInputDevice() : deviceByUid(u)) != E.input.dev;
}
static bool inStart(uint32_t dev, std::string& err) {
    gInputEpoch.fetch_add(1);
    inAsk();
    return E.input.start(dev, onInput, nullptr, err);
}
static std::string inputCmd(const Msg& m) {
    if (!m.flag("on")) {
        if (E.recArmed.load() || E.recRun.load()) return "\"ok\":false,\"error\":\"recording: send record off first\"";
        E.monWant = false; if (gHear.on.load() || LTC.follow.load()) return "\"ok\":true,\"on\":true"; if (retroInput() || gEarWant) { inputIdle(); return "\"ok\":true,\"on\":true"; } E.monCh = 0; inStop(); E.inOn = false; return "\"ok\":true,\"on\":false";
    }
    if (E.recRun.load()) return "\"ok\":false,\"error\":\"recording: send record off first\"";
    const bool net = m.str("uid") == "link", comp = m.str("uid") == "computer";   // task NGP8: the computer's own sound (coreaudio.h, kComputerAudioDevice)
    uint32_t dev = net ? 0 : comp ? kComputerAudioDevice : al::daw::owns(E.dev) ? al::daw::DEVICE : m.has("uid") && !m.str("uid").empty() ? deviceByUid(m.str("uid")) : defaultInputDevice();
    if (!dev && !net) return m.has("uid") && !m.str("uid").empty() ? "\"ok\":false,\"error\":\"the chosen input is not connected\"" : "\"ok\":false,\"error\":\"no input is connected\"";
    std::string err;
    gRetroIn = false;
    { std::lock_guard<std::mutex> l(gEar.m); if (!gEarWant || gEarUid != m.str("uid") || gInUid != gEarUid) gEar.cut(); }
    HG.physicalInput.store(false, std::memory_order_release);
    gRoomOpened = false;
    if (net) { inStop(); if (!netStart(err)) { E.inOn = false; return "\"ok\":false,\"error\":" + jstr(err); } }
    else { NETIN.stop(); if (!inStart(dev, err)) { E.inOn = false; return "\"ok\":false,\"error\":" + jstr(err); } }
    gInUid = m.str("uid");
    HG.inputGen.fetch_add(1, std::memory_order_release);
    HG.physicalInput.store(!net && !comp, std::memory_order_release);
    if (gEarWant && gInUid == gEarUid) { std::lock_guard<std::mutex> l(gEar.m); if (const uint64_t c = gEar.channels()) gEar.on = gEar.set(gEar.sec, E.input.rate, c); }   // the sound from before Record goes on
    if (retroInput() && gInUid == gRetroUid) gRetroIn = NPR.set(NPR.sec(), E.input.rate);   // the sound buffer goes on, at this input's rate
    E.inOn = true; E.monCh = std::min(E.input.channels, (int)Eng::MONS);   // alengine 0.17: monitoring reads these
    DeviceInfo d = comp || net ? DeviceInfo() : deviceInfo(dev);
    if (comp) { d.name = "Computer audio"; d.uid = "computer"; }
    if (net) { d.name = "Ableton Link Audio"; d.uid = "link"; }
    const std::string warn = "";
    return "\"ok\":true,\"on\":true,\"device\":" + jstr(d.name) + ",\"uid\":" + jstr(d.uid) + ",\"channels\":" + std::to_string(E.input.channels) + ",\"rate\":" + jnum(E.input.rate) + ",\"latencyFrames\":" + std::to_string(E.input.latencyFrames) + ",\"warning\":" + jstr(warn);
}
// {"cmd":"roundtrip"[,"uid":input][,"ch":0..]}: the way from the output back into the input, measured with six clicks (3 s).
// {"ev":"roundtrip","ok":b,"ms":total,"deviceMs":what the two devices report,"extraMs":the rest: what a take would land late by}
static std::string tripCmd(const Msg& m) {
    if (E.recArmed.load() || E.recRun.load()) return "\"ok\":false,\"error\":\"a take is recording\"";
    if (E.bouncing.load()) return "\"ok\":false,\"error\":\"an export is running\"";
    if (!E.isOpen.load()) return "\"ok\":false,\"error\":\"no output is open\"";
    if (NPX.working.load() || NPW.working.load() || NPK.working.load()) return "\"ok\":false,\"error\":\"it is measuring already\"";
    if (gTripThread.joinable()) gTripThread.join();
    if (E.playing.load()) E.stopReq = true;
    const bool opened = !E.inOn.load();
    if (opened) { Msg on; on.v["on"] = "true"; if (m.has("uid")) on.v["uid"] = m.str("uid"); const std::string r = inputCmd(on); if (r.compare(0, 9, "\"ok\":true") != 0) return r; }
    const DeviceInfo d = outInfo(); const double outR = E.rate.load(), inR = E.input.rate;
    const double dev = d.way() / outR * 1000 + E.input.latencyFrames / inR * 1000;
    const int ch = m.has("ch") ? (int)m.num("ch", -1) : -1;
    NPX.cancel = false; NPX.working = true;
    gTripThread = std::thread([opened, dev, outR, inR, ch] {
        auto rest = [](int ms) { for (int k = 0; k < ms / 10 && !NPX.cancel.load(); k++) std::this_thread::sleep_for(std::chrono::milliseconds(10)); };
        rest(150);   // the song has faded out
        NPX.arm(outR, inR, ch);
        for (int k = 0; k < 500 && !NPX.done() && !NPX.cancel.load(); k++) rest(10);
        NPX.disarm();
        if (!NPX.cancel.load()) {
            const al::np::RoundTrip::Result r = NPX.measure();
            say(std::string("{\"ev\":\"roundtrip\",\"ok\":") + tf(r.ok) + ",\"ms\":" + jnum(std::round(r.ms * 100) / 100) + ",\"deviceMs\":" + jnum(std::round(dev * 100) / 100) + ",\"extraMs\":" + jnum(std::round((r.ms - dev) * 100) / 100)
                + ",\"spreadMs\":" + jnum(std::round(r.spread * 100) / 100) + ",\"found\":" + std::to_string(r.found) + ",\"level\":" + jnum(r.level) + ",\"error\":" + jstr(r.why) + "}");
        }
        while (opened && !NPX.cancel.load()) {   // the input it opened closes again, unless a track listens to it by now
            std::unique_lock<std::mutex> l(E.cmdM, std::try_to_lock);
            if (!l.owns_lock()) { rest(10); continue; }
            inputIdle();
            break;
        }
        NPX.working = false;
    });
    return "\"ok\":true,\"seconds\":" + jnum(al::np::RoundTrip::SECONDS);
}
// {"cmd":"keydelay"[,"uid":input][,"n":track: the engine plays the notes itself, through a cable or a microphone][,"stop":true]}: key_delay.h.
// {"ev":"keydelay","keys":n,"of":6} for each key heard, then {"ev":"keydelay","ok":b,"ms":the middle,"lo","hi","found","played",
//  "insideMs":from the note's arrival to the block that carries it,"cardMs":what the output reports,"error":why not}
static void latencyFresh();   // device.inc
static std::string keyDelayCmd(const Msg& m) {
    if (m.flag("stop")) { if (KEYD.measures()) NPX.cancel = true; return "\"ok\":true"; }
    if (E.recArmed.load() || E.recRun.load()) return "\"ok\":false,\"error\":\"a take is recording\"";
    if (E.bouncing.load()) return "\"ok\":false,\"error\":\"an export is running\"";
    if (!E.isOpen.load()) return "\"ok\":false,\"error\":\"no output is open\"";
    if (NPX.working.load() || NPW.working.load() || NPK.working.load()) return "\"ok\":false,\"error\":\"it is measuring already\"";
    const std::string self = m.str("n");
    if (gTripThread.joinable()) gTripThread.join();
    if (E.playing.load()) E.stopReq = true;
    const bool opened = !E.inOn.load();
    if (opened) { Msg on; on.v["on"] = "true"; if (m.has("uid")) on.v["uid"] = m.str("uid"); const std::string r = inputCmd(on); if (r.compare(0, 9, "\"ok\":true") != 0) return r; }
    latencyFresh();
    const double outR = E.rate.load(), inR = E.input.rate, card = E.outLat.load() / outR * 1000, late = inLate() / inR * 1000, secs = self.empty() ? 25 : 5;
    NPX.cancel = false; NPX.working = true;
    gTripThread = std::thread([opened, self, outR, inR, card, late, secs] {
        auto rest = [](int ms) { for (int k = 0; k < ms / 10 && !NPX.cancel.load(); k++) std::this_thread::sleep_for(std::chrono::milliseconds(10)); };
        rest(150);   // the song has faded out
        KEYD.arm(outR, inR, secs, !self.empty(), late);
        int said = 0, k = 0; uint32_t rnd = 2463534242u;
        for (int t = 0; t < (int)(secs * 100) + 200 && !KEYD.done() && !NPX.cancel.load(); t++) {
            if (!self.empty() && t >= 30 && (t - 30) % 45 == 0 && k < 8) {   // at any moment of a block, as a player's
                rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; std::this_thread::sleep_for(std::chrono::microseconds(rnd % 12000));
                pushLive(self, LV_ON, 60, .8f); rest(20); pushLive(self, LV_OFF, 60, 0); k++;
            }
            rest(10);
            const int now = KEYD.keys(); if (now != said) { said = now; if (self.empty()) say("{\"ev\":\"keydelay\",\"keys\":" + std::to_string(std::min(now, al::np::KeyDelay::KEYS)) + ",\"of\":" + std::to_string(al::np::KeyDelay::KEYS) + "}"); }
            if (said >= (self.empty() ? al::np::KeyDelay::KEYS : 8)) { rest(500); break; }   // the last one still comes in
        }
        KEYD.disarm();
        if (!NPX.cancel.load()) {
            const al::np::KeyDelay::Result r = KEYD.measure(); auto two = [](double v) { return jnum(std::round(v * 100) / 100); };
            say(std::string("{\"ev\":\"keydelay\",\"ok\":") + tf(r.ok) + ",\"ms\":" + two(r.ms) + ",\"lo\":" + two(r.found ? r.lo : 0) + ",\"hi\":" + two(r.found ? r.hi : 0) + ",\"found\":" + std::to_string(r.found) + ",\"played\":" + std::to_string(r.played)
                + ",\"insideMs\":" + two(r.insideMs) + ",\"cardMs\":" + two(card) + ",\"level\":" + jnum(r.level) + ",\"error\":" + jstr(r.why) + "}");
        } else say("{\"ev\":\"keydelay\",\"ok\":false,\"error\":\"stopped\"}");
        for (int k = 0; opened && k < 300; k++) {   // the input it opened closes again, unless a track listens to it by now
            std::unique_lock<std::mutex> l(E.cmdM, std::try_to_lock);
            if (l.owns_lock()) { inputIdle(); break; }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        NPX.working = false;
    });
    return "\"ok\":true,\"seconds\":" + jnum(secs) + ",\"keys\":" + std::to_string(al::np::KeyDelay::KEYS);
}
// {"cmd":"outboard","id":the device's name[,"synth":true: the instrument, id its track's]}: the way through the hardware of this Outboard, measured in the device itself with six chirps
// (3 s). The answer comes when it is done: "ms", or "error" ("silent": nothing came back; "lost": something else did; "busy")
static std::string outboardCmd(const Msg& m, const std::string& re) {
    if (E.recArmed.load() || E.recRun.load() || E.bouncing.load() || NPX.working.load() || NPW.working.load() || NPK.working.load()) return "\"ok\":false,\"error\":\"busy\"";
    if (!E.isOpen.load() || !E.inOn.load() || !outb::hub().ready.load()) return "\"ok\":false,\"error\":\"closed\"";
    if (gTripThread.joinable()) gTripThread.join();
    outb::Hub& H = outb::hub(); H.who = outb::numberOf(m.str("id")); NPX.cancel = false; NPX.working = true;
    const double sr = E.rate.load(); const bool synth = m.flag("synth");   // synth: the instrument, measured with six notes
    gTripThread = std::thread([&H, re, sr, synth] {
        std::this_thread::sleep_for(std::chrono::milliseconds(700));   // the input may have opened just now: its clock is compared first
        if (synth) H.notes.arm(sr); else H.trip.arm(sr, sr, -1);
        for (int k = 0; k < 600 && !(synth ? H.notes.finished.load() : H.trip.done()) && !NPX.cancel.load(); k++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        H.trip.disarm(); H.notes.disarm(); H.who = 0;
        if (!NPX.cancel.load()) {
            const al::np::RoundTrip::Result r = synth ? H.notes.measure() : H.trip.measure();
            say(re + "\"ok\":" + tf(r.ok) + ",\"ms\":" + jnum(std::round(r.ms * 1000) / 1000) + ",\"found\":" + std::to_string(r.found) + ",\"level\":" + jnum(r.level) + ",\"error\":" + jstr(r.ok ? "" : r.level < 1e-4 ? "silent" : "lost") + "}");
        }
        NPX.working = false;
    });
    return "";
}
// room correction (np_room.h says what the lines mean)
static std::atomic<bool> gRoomQuit{false};
static void latencyFresh() { const DeviceInfo d = outInfo(); E.outLat = (double)d.way() + NPK.leadFrames() + eqLead(); }
static double dbOf(double v) { return std::round(200 * std::log10(std::max(1e-6, v))) / 10; }
static std::string roomList(const std::vector<double>& v, size_t from = 0) { std::string t = "["; for (size_t i = from; i < v.size(); i++) t += (i > from ? "," : "") + jnum(std::round(v[i] * 100) / 100); return t + "]"; }
static void roomFree() { NPW.listens = false; if (gRoomThread.joinable()) gRoomThread.join(); }   // whoever measures next has the thread
static void roomInputBack() {   // then it closes again, unless a track listens to it by now
    while (gRoomOpened.load()) {
        std::unique_lock<std::mutex> l(E.cmdM, std::try_to_lock);
        if (!l.owns_lock()) { if (gRoomQuit.load() || NPW.waited.load()) break; std::this_thread::sleep_for(std::chrono::milliseconds(10)); continue; }
        gRoomOpened = false; inputIdle();
    }
}
static std::string roomInput(const Msg& m) {   // "" = the input runs
    const bool other = m.has("uid") && gInUid != m.str("uid");
    if (E.inOn.load() && !other) return "";
    if (E.inOn.load() && (E.monWant.load() || gHear.on.load())) return "\"ok\":false,\"error\":\"a track listens to another input\"";
    Msg on; on.v["on"] = "true"; if (m.has("uid")) on.v["uid"] = m.str("uid");
    const std::string r = inputCmd(on); if (r.compare(0, 9, "\"ok\":true") != 0) return r;
    gRoomOpened = true; return "";
}
// {"ev":"roomlive","step":"quiet"|"sweep"|"work"|"listen","speaker":0..,"at":0..1,"hz":what plays now, 0 = noise,"peak":dB,"rms":dB,
//  "noise":[241 dB, once],"new":[[speaker,first point,dB,...],...]}
struct RoomTeller {
    al::room::Live live; std::vector<int> said; int looks = 0; bool noise = false; size_t was = 0;
    void begin() { live.begin(NPW.what(), NPW.rate()); said.assign((size_t)NPW.what().speakers, 0); }
    void tell() {
        const size_t n = NPW.have(); if (n == was) return;
        const al::room::Plan& p = NPW.what(); const double rate = NPW.rate(), t = n / rate; const float* x = NPW.data(); float top = 0; double e = 0;
        for (size_t i = was; i < n; i++) top = std::max(top, std::fabs(x[i])), e += x[i] * x[i];
        std::string s = "\"at\":" + jnum(std::round(t / p.length() * 1000) / 1000) + ",\"peak\":" + jnum(dbOf(top)) + ",\"rms\":" + jnum(dbOf(std::sqrt(e / (n - was)))); was = n;
        live.feed(x, n); int k = p.speakers - 1; while (k > 0 && t < p.start(k)) k--;
        if (p.noise && live.looks != looks) looks = live.looks, said[(size_t)k] = 0;   // the whole curve anew
        if (t < p.start(0)) s = "\"step\":\"quiet\"," + s; else s = "\"step\":\"sweep\",\"speaker\":" + std::to_string(k) + ",\"hz\":" + jnum(p.noise ? 0 : std::round(p.hzAt(t - p.start(k), rate))) + "," + s;
        if (!noise && !live.noise.empty()) { noise = true; s += ",\"noise\":" + roomList(live.noise); }
        std::string more;
        for (size_t c = 0; c < said.size(); c++) { std::string l; int i = said[c]; for (; (p.noise || i < live.next[c]) && i < al::room::kPoints && std::isfinite(live.db[c][(size_t)i]); i++) l += "," + jnum(std::round(live.db[c][(size_t)i] * 10) / 10); if (!l.empty()) more += (more.empty() ? "[" : ",[") + std::to_string(c) + "," + std::to_string(said[c]) + l + "]"; said[c] = i; }
        if (!more.empty()) s += ",\"new\":[" + more + "]";
        say("{\"ev\":\"roomlive\"," + s + "}");
    }
};
static std::string roomListenCmd(const Msg& m) {
    if (!m.flag("on")) { NPW.listens = false; return "\"ok\":true,\"on\":false"; }
    if (NPX.working.load() || NPW.working.load() || NPK.working.load()) return "\"ok\":false,\"error\":\"it is measuring\"";
    NPW.waited = true; roomFree(); NPW.waited = false; const std::string err = roomInput(m); if (!err.empty()) return err;
    NPW.listenCh = m.has("ch") ? (int)m.num("ch", 0) : 0; NPW.peak = 0; NPW.power = 0; NPW.listens = true;
    gRoomThread = std::thread([] {
        while (NPW.listens.load() && !gRoomQuit.load()) {
            for (int k = 0; k < 5 && NPW.listens.load(); k++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            say("{\"ev\":\"roomlive\",\"step\":\"listen\",\"peak\":" + jnum(dbOf(NPW.peak.exchange(0))) + ",\"rms\":" + jnum(dbOf(std::sqrt(std::max(0.f, NPW.power.load())))) + "}");
        }
        NPW.listens = false; roomInputBack();
    });
    return "\"ok\":true,\"on\":true";
}
// {"ev":"roomsweep","ok":b,"fault":"silent|quiet|clipped|side|gap","missing":the speaker that is not heard,"through":b,"clear":dB over the noise,"lateMs":...,
//  "ppm":how far the clocks run apart,"sway":dB the microphone turned itself up,"level":the loudest that came in,"noise":[...],"side":[{"db":[241 levels, 20 Hz to 20 kHz],
//  "clean":[dB over the noise],"low":the sound below 1.6 kHz as 16 bit in base64,"scale":...,"arriveMs":...,"clear":dB,"dirt":dB},...]}
static std::string roomSweepCmd(const Msg& m) {
    const double db = m.num("db", -20); al::room::Plan plan; plan.seconds = std::round(m.num("sec", 4) * 20) / 20; plan.speakers = (int)m.num("speakers", 2); plan.noise = m.str("sound") == "noise";
    if (!(db >= -60 && db <= -6)) return "\"ok\":false,\"error\":\"db is -60 to -6\"";
    if (!(plan.seconds >= 2 && plan.seconds <= 12) || plan.speakers < 1 || plan.speakers > 2) return "\"ok\":false,\"error\":\"sec is 2 to 12, speakers 1 or 2\"";
    if (E.recArmed.load() || E.recRun.load()) return "\"ok\":false,\"error\":\"a take is recording\"";
    if (E.bouncing.load()) return "\"ok\":false,\"error\":\"an export is running\"";
    if (!E.isOpen.load()) return "\"ok\":false,\"error\":\"no output is open\"";
    if (NPX.working.load() || NPW.working.load() || NPK.working.load()) return "\"ok\":false,\"error\":\"it is measuring already\"";
    NPW.waited = true; roomFree(); NPW.waited = false;
    if (E.playing.load()) E.stopReq = true;
    const bool remote = m.str("from") == "phone"; if (remote && !(m.num("rate", 0) >= 8000 && m.num("rate", 0) <= 192000)) return "\"ok\":false,\"error\":\"rate is 8000 to 192000\"";
    const std::string err = remote ? "" : roomInput(m); if (!err.empty()) return err;
    const double outR = E.rate.load(), inR = remote ? m.num("rate", 0) : E.input.rate; const int ch = m.has("ch") ? (int)m.num("ch", 0) : 0; const bool through = m.flag("through");
    NPW.cancel = false; NPW.working = true;
    gRoomThread = std::thread([outR, inR, ch, db, plan, through, remote] {
        auto rest = [](int ms) { for (int k = 0; k < ms / 10 && !NPW.cancel.load(); k++) std::this_thread::sleep_for(std::chrono::milliseconds(10)); };
        rest(150);   // the song has faded out
        NPW.arm(outR, inR, ch, std::pow(10.0, db / 20), plan, through, remote); RoomTeller t; t.begin();
        for (int k = 0; k < (int)(plan.length() * 25) + (remote ? 250 : 50) && !NPW.done() && !NPW.cancel.load(); k++) { rest(40); t.tell(); }
        NPW.disarm(); std::string result;
        if (!NPW.cancel.load()) {
            say("{\"ev\":\"roomlive\",\"step\":\"work\",\"at\":1}");
            const al::room::Spot s = NPW.measure(); float peak = 0; for (size_t i = 0; i < NPW.have(); i++) peak = std::max(peak, std::fabs(NPW.data()[i]));
            static const char* why[] = {"", "silent", "quiet", "clipped", "side", "gap"}; std::string sides;
            for (const al::room::Side& x : s.side) {
                float top = 1e-9f; for (float v : x.low) top = std::max(top, std::fabs(v));
                std::vector<int16_t> low; for (float v : x.low) low.push_back((int16_t)std::lround(v / top * 32767));
                char scale[32]; std::snprintf(scale, sizeof scale, "%.6g", top);
                sides += std::string(sides.empty() ? "" : ",") + "{\"db\":" + roomList(x.db) + ",\"clean\":" + roomList(x.clean) + ",\"low\":\"" + al::dsp::packInt16(low) + "\",\"scale\":" + scale
                    + ",\"arriveMs\":" + jnum(std::round(x.arriveMs * 1000) / 1000) + ",\"clear\":" + jnum(std::round(x.clear * 10) / 10) + ",\"dirt\":" + jnum(std::round(x.dirt * 10) / 10) + "}";
            }
            result = std::string("{\"ev\":\"roomsweep\",\"ok\":") + tf(s.ok()) + ",\"fault\":" + jstr(why[(int)s.fault]) + ",\"missing\":" + std::to_string(s.missing) + ",\"through\":" + tf(through) + ",\"clear\":" + jnum(std::round(s.clear * 10) / 10)
                + ",\"lateMs\":" + jnum(std::round(s.lateMs * 100) / 100) + ",\"ppm\":" + jnum(std::round(s.ppm * 100) / 100) + ",\"sway\":" + jnum(std::round(s.sway * 10) / 10) + ",\"level\":" + jnum(peak) + ",\"noise\":" + roomList(s.noise) + ",\"side\":[" + sides + "]}";
        }
        roomInputBack(); NPW.working = false;
        if (!result.empty()) say(result);   // last: the answer to it may be the next sweep
    });
    return "\"ok\":true,\"seconds\":" + jnum(plan.length());
}
static std::string roomHeardCmd(const Msg& m) {   // from a phone
    const std::vector<uint8_t> b = al::dsp::fromBase64(m.str("pcm")); std::vector<float> x; x.reserve(b.size() / 2);
    for (size_t i = 0; i + 1 < b.size(); i += 2) x.push_back((float)(int16_t)(uint16_t)(b[i] | b[i + 1] << 8) / 32768.f);
    NPW.hear(x); return std::string("\"ok\":true,\"on\":") + tf(NPW.on());
}
// several sound cards (np_cards.h)
static std::string cardStatCmd() {
    std::lock_guard<std::mutex> g(NPK.m); const double rate = E.rate.load();
    std::string s = "\"ok\":true,\"later\":" + jnum(rate > 0 ? std::round(NPK.leadFrames() / rate * 1e5) / 100 : 0) + ",\"cards\":[";
    static const char* say[] = {"waiting", "finding", "in step"};
    for (size_t i = 0; i < NPK.cards.size(); i++) {
        const auto& c = *NPK.cards[i];
        s += std::string(i ? "," : "") + "{\"uid\":" + jstr(c.want.uid) + ",\"state\":" + jstr(c.error.empty() ? say[std::clamp(c.follow.state.load(), 0, 2)] : "off") + ",\"error\":" + jstr(c.error)
            + ",\"rate\":" + jnum(c.rate) + ",\"ppm\":" + jnum(std::round(c.follow.ppm.load() * 10) / 10) + ",\"offMs\":" + jnum(std::round(c.follow.off.load() * 1e5) / 100) + ",\"gaps\":" + std::to_string(c.follow.gaps.load()) + "}";
    }
    return s + "]";
}
static std::string cardsCmd(const Msg& m) {
    JValue a; std::string err; const double ms = m.num("ms", 0); std::vector<al::np::Cards::Want> v;
    if (NPK.working.load()) return "\"ok\":false,\"error\":\"it is measuring\"";
    if (!(ms >= 0 && ms <= 500)) return "\"ok\":false,\"error\":\"ms is 0 to 500\"";
    if (!parseJson(m.has("list") ? m.str("list") : "[]", a, err) || a.t != JValue::Array || a.a.size() > (size_t)al::np::Cards::MOST) return "\"ok\":false,\"error\":\"list: up to 4 of {uid, ms, db}\"";
    for (auto& x : a.a) {
        al::np::Cards::Want w; if (x.t != JValue::Object) return "\"ok\":false,\"error\":\"a card is {uid, ms, db}\"";
        if (const JValue* q = x.get("uid")) w.uid = q->str("");
        if (const JValue* q = x.get("ms")) w.ms = q->num(0);
        if (const JValue* q = x.get("db")) w.db = q->num(0);
        if (w.uid.empty() || !(w.ms >= 0 && w.ms <= 500) || !(w.db >= -60 && w.db <= 0)) return "\"ok\":false,\"error\":\"a card has a uid, ms 0 to 500, db -60 to 0\"";
        for (auto& o : v) if (o.uid == w.uid) return "\"ok\":false,\"error\":\"a card stands in the list once\"";
        v.push_back(w);
    }
    if (v.empty()) NPK.close(E.isOpen.load() ? E.dev.load() : 0); else NPK.set(v, ms, E.isOpen.load() ? E.dev.load() : 0);
    latencyFresh();
    return cardStatCmd();
}
// speakers (np_cards.h): every output of every card with its share of the song
static std::string speakerStatCmd() {
    std::lock_guard<std::mutex> g(NPK.m); std::string s = "\"ok\":true,\"speakers\":[";
    for (size_t i = 0; i < NPK.speakers.size(); i++) {
        const auto& p = NPK.speakers[i]; const bool there = p.card >= 0, step = p.card <= 0 || NPK.cards[(size_t)p.card - 1]->follow.state == al::follow::Follower::inStep;
        s += std::string(i ? "," : "") + "{\"id\":" + jstr(p.id) + ",\"state\":" + jstr(!there ? "off" : step ? "plays" : "finding") + ",\"error\":" + jstr(p.error) + ",\"card\":" + std::to_string(p.card) + "}";
    }
    return s + "]";
}
static std::string speakersCmd(const Msg& m) {
    JValue a; std::string err; std::vector<al::np::Cards::Speaker> v;
    if (NPK.working.load()) return "\"ok\":false,\"error\":\"it is measuring\"";
    if (!parseJson(m.has("list") ? m.str("list") : "[]", a, err) || a.t != JValue::Array || a.a.size() > (size_t)al::np::Cards::SPEAKERS) return "\"ok\":false,\"error\":\"list: up to 16 of {id, uid, ch, l, r, db, ms}\"";
    for (auto& x : a.a) {
        al::np::Cards::Speaker w; if (x.t != JValue::Object) return "\"ok\":false,\"error\":\"a speaker is {id, uid, ch, l, r, db, ms}\"";
        double ch = 0;
        if (const JValue* q = x.get("id")) w.id = q->str("");
        if (const JValue* q = x.get("uid")) w.uid = q->str("");
        if (const JValue* q = x.get("ch")) ch = q->num(-1);
        if (const JValue* q = x.get("l")) w.l = q->num(9);
        if (const JValue* q = x.get("r")) w.r = q->num(9);
        if (const JValue* q = x.get("db")) w.db = q->num(9);
        if (const JValue* q = x.get("ms")) w.ms = q->num(-1);
        if (const JValue* q = x.get("top")) w.top = q->num(9);
        if (const JValue* q = x.get("lo")) w.lo = q->num(-1);
        if (const JValue* q = x.get("hi")) w.hi = q->num(-1);
        if (!(w.lo == 0 || (w.lo >= 20 && w.lo <= 12000)) || !(w.hi == 0 || (w.hi >= 30 && w.hi <= 20000)) || (w.hi > 0 && w.hi < w.lo * 1.2))
            return "\"ok\":false,\"error\":\"lo is 0 or 20 to 12000 Hz, hi 0 or 30 to 20000 Hz and above lo\"";
        if (const JValue* q = x.get("buses")) {   // its share of a bus's left and right (np_buses.h)
            if (q->t != JValue::Array) return "\"ok\":false,\"error\":\"buses: a list of {b, l, r}\"";
            for (auto& y : q->a) {
                const JValue* b = y.t == JValue::Object ? y.get("b") : nullptr; const double k = b ? b->num(-1) : -1, l = y.t == JValue::Object && y.get("l") ? y.get("l")->num(9) : 1, r = y.t == JValue::Object && y.get("r") ? y.get("r")->num(9) : 1;
                if (!(k >= 0 && k < al::np::Buses::N && k == std::floor(k)) || !(std::fabs(l) <= 1 && std::fabs(r) <= 1)) return "\"ok\":false,\"error\":\"a bus share is b 0 to 3, l and r -1 to 1\"";
                w.bus[2 * (int)k] = l; w.bus[2 * (int)k + 1] = r;
            }
        }
        if (w.id.empty() || !(ch >= 0 && ch < al::np::Cards::OUTS && ch == std::floor(ch)) || !(std::fabs(w.l) <= 1 && std::fabs(w.r) <= 1) || !(w.db >= -60 && w.db <= 0) || !(w.ms >= 0 && w.ms <= 500) || !(w.top >= -60 && w.top <= 0))
            return "\"ok\":false,\"error\":\"a speaker has an id, ch 0 to 31, l and r -1 to 1, db and top -60 to 0, ms 0 to 500\"";
        for (auto& o : v) if (o.id == w.id) return "\"ok\":false,\"error\":\"a speaker stands in the list once\"";
        w.ch = (int)ch; v.push_back(w);
    }
    NPK.setSpeakers(v, E.isOpen.load() ? E.dev.load() : 0);
    return speakerStatCmd();
}
// {"cmd":"speakerroutes"} (np_buses.h): which track or group goes to which bus
static std::string speakerRoutesCmd(const Msg& m) {
    JValue a; std::string err; std::vector<al::np::Buses::Want> v;
    if (m.has("list")) {
        if (!parseJson(m.str("list"), a, err) || a.t != JValue::Array || a.a.size() > (size_t)al::np::Buses::ROUTES) return "\"ok\":false,\"error\":\"list: up to 32 of {track, bus}\"";
        for (auto& x : a.a) {
            al::np::Buses::Want w; double b = -1; if (x.t != JValue::Object) return "\"ok\":false,\"error\":\"a route is {track, bus}\"";
            if (const JValue* q = x.get("track")) w.track = q->str("");
            if (const JValue* q = x.get("bus")) b = q->num(-1);
            if (w.track.empty() || w.track.size() >= (size_t)al::np::Buses::IDLEN || !(b >= 0 && b < al::np::Buses::N && b == std::floor(b))) return "\"ok\":false,\"error\":\"a route has a track and a bus 0 to 3\"";
            for (auto& o : v) if (o.track == w.track) return "\"ok\":false,\"error\":\"a track stands in the list once\"";
            w.bus = (int)b; v.push_back(w);
        }
        if (!v.empty()) NPK.buses();   // room for the buses on the way to every card
        if (!v.empty() || NPB.ready.load()) NPB.set(v);
    }
    std::lock_guard<std::mutex> g(NPB.m); std::string s = "\"ok\":true,\"routes\":[";
    for (size_t i = 0; i < NPB.routes.size(); i++) {
        const auto& w = NPB.routes[i]; const char* state = "not in the song";
        if (BusGraph* G = E.graph) for (size_t k = 0; k < G->nodes.size(); k++) if (G->nodes[k].id == w.track) {
            state = "in a group"; for (auto& c : G->masterIn) if (c.from == (int)k && !c.send && c.aux < 0 && !c.pre) state = "routed";
        }
        s += std::string(i ? "," : "") + "{\"track\":" + jstr(w.track) + ",\"bus\":" + std::to_string(w.bus) + ",\"state\":" + jstr(state) + "}";
    }
    return s + "]";
}
static std::string speakerFindCmd(const Msg& m) {
    const double sec = m.num("seconds", 3), db = m.num("db", -20); const std::string id = m.str("id");
    if (!(sec >= 0 && sec <= 10) || !(db >= -60 && db <= -6)) return "\"ok\":false,\"error\":\"seconds 0 to 10, db -60 to -6\"";
    if (NPK.working.load()) return "\"ok\":false,\"error\":\"it is measuring\"";
    int who = -1; std::string why = "no such speaker";
    { std::lock_guard<std::mutex> g(NPK.m); for (size_t i = 0; i < NPK.speakers.size(); i++) if (NPK.speakers[i].id == id) { if (NPK.speakers[i].card >= 0) who = (int)i; else why = NPK.speakers[i].error; } }
    if (sec > 0 && who < 0) return "\"ok\":false,\"error\":" + jstr(why);
    NPK.find(who, sec, std::pow(10.0, db / 20));
    return "\"ok\":true,\"seconds\":" + jnum(sec);
}
// {"cmd":"cardline"}: {"ev":"cardline","ok":b,"ms":[how much later the leader and each card have to play],"silent":the card that was not heard}
// {"cmd":"speakerline"}: the same for every speaker that plays: {"ev":"speakerline","ok":b,"speakers":[{"id","at","level","ms","db"}],"silent":id}
static std::string lineCmd(const Msg& m, bool each) {
    const double db = m.num("db", -20);
    if (!(db >= -60 && db <= -6)) return "\"ok\":false,\"error\":\"db is -60 to -6\"";
    if (E.recArmed.load() || E.recRun.load()) return "\"ok\":false,\"error\":\"a take is recording\"";
    if (E.bouncing.load()) return "\"ok\":false,\"error\":\"an export is running\"";
    if (!E.isOpen.load()) return "\"ok\":false,\"error\":\"no output is open\"";
    if (NPX.working.load() || NPW.working.load() || NPK.working.load()) return "\"ok\":false,\"error\":\"it is measuring already\"";
    std::vector<double> was, wasDb, own; std::vector<std::string> ids;   // how much later each plays now (own: of that its card's part), how loud, who
    { std::lock_guard<std::mutex> g(NPK.m);
      if (!each && !NPK.speakers.empty()) return "\"ok\":false,\"error\":\"there are speakers: speakerline\"";
      for (auto& c : NPK.cards) if (c->error.empty() && c->follow.state != al::follow::Follower::inStep) return "\"ok\":false,\"error\":\"not every card plays\"";
      if (!each) { was.push_back(NPK.ms); for (auto& c : NPK.cards) { if (!c->error.empty()) return "\"ok\":false,\"error\":\"not every card plays\""; was.push_back(c->want.ms); } }
      else for (auto& p : NPK.speakers) if (p.card >= 0) {
          const double card = p.card == 0 ? (NPK.cards.empty() ? 0 : NPK.ms) : NPK.cards[(size_t)p.card - 1]->want.ms;
          own.push_back(card); was.push_back(card + p.ms); wasDb.push_back(p.db); ids.push_back(p.id);
      } }
    if (was.size() < 2) return each ? "\"ok\":false,\"error\":\"fewer than two speakers play\"" : "\"ok\":false,\"error\":\"there is one card\"";
    NPW.waited = true; roomFree(); NPW.waited = false;
    if (E.playing.load()) E.stopReq = true;
    NPK.find(-1, 0, 0);
    const bool fresh = !E.inOn.load(), opened = gRoomOpened.exchange(false) || fresh;
    if (fresh) { Msg on; on.v["on"] = "true"; if (m.has("uid")) on.v["uid"] = m.str("uid"); const std::string r = inputCmd(on); if (r.compare(0, 9, "\"ok\":true") != 0) return r; }
    const double outR = E.rate.load(), inR = E.input.rate; const int ch = m.has("ch") ? (int)m.num("ch", 0) : 0;
    NPK.cancel = false; NPK.working = true;
    gRoomThread = std::thread([opened, outR, inR, ch, db, was, wasDb, own, ids, each] {
        auto rest = [](int ms) { for (int k = 0; k < ms / 10 && !NPK.cancel.load(); k++) std::this_thread::sleep_for(std::chrono::milliseconds(10)); };
        rest(300);
        const std::string name = each ? "speakerline" : "cardline";
        bool armed = true; if (each) armed = NPK.armSpeakers(outR, inR, ch, std::pow(10.0, db / 20)) == (int)was.size(); else NPK.arm(outR, inR, ch, std::pow(10.0, db / 20));
        for (int k = 0; armed && k < (int)(NPK.seconds() * 100) + 200 && !NPK.done() && !NPK.cancel.load(); k++) rest(10);
        const bool full = armed && NPK.done(); NPK.disarm(); std::string result;
        if (!NPK.cancel.load()) {
            int which = -1; std::vector<double> t, lv; std::vector<int> sign; if (full) t = NPK.measure(&which, &lv, &sign);
            const bool ok = t.size() == was.size() && (!each || lv.size() == was.size());
            if (!each) {
                std::string l; if (ok) {
                    double most = -1e9, least = 1e9; for (size_t i = 0; i < t.size(); i++) most = std::max(most, t[i] * 1000);
                    for (size_t i = 0; i < t.size(); i++) { t[i] = was[i] + most - t[i] * 1000; least = std::min(least, t[i]); }
                    for (size_t i = 0; i < t.size(); i++) l += (i ? "," : "") + jnum(std::round((t[i] - least) * 100) / 100);
                }
                result = std::string("{\"ev\":\"cardline\",\"ok\":") + tf(!l.empty()) + ",\"ms\":[" + l + "],\"silent\":" + std::to_string(which) + "}";
            } else {
                // as the speakers are: when each arrives and how loud, its own ms and db taken out. Then what makes them arrive together
                // (the card's part of the delay stays as it is) and as loud as the quietest
                std::string l; bool apart = false;
                if (ok) {
                    std::vector<double> at(t.size()), level(t.size()); double first = 1e9, last = -1e9, loud = -1e9, quiet = 1e9;
                    for (size_t i = 0; i < t.size(); i++) { at[i] = t[i] * 1000 - was[i]; level[i] = lv[i] - wasDb[i]; first = std::min(first, at[i]); last = std::max(last, at[i] + own[i]); loud = std::max(loud, level[i]); quiet = std::min(quiet, level[i]); }
                    for (size_t i = 0; i < t.size(); i++) {
                        const double ms = last - at[i] - own[i], d = std::max(-60.0, quiet - level[i]); apart = apart || ms > 500;
                        l += std::string(i ? "," : "") + "{\"id\":" + jstr(ids[i]) + ",\"at\":" + jnum(std::round((at[i] - first) * 1000) / 1000) + ",\"level\":" + jnum(std::round((level[i] - loud) * 100) / 100) + ",\"sign\":" + std::to_string(i < sign.size() ? sign[i] : 1)
                            + ",\"ms\":" + jnum(std::round(std::min(500.0, ms) * 1000) / 1000) + ",\"db\":" + jnum(std::round(d * 100) / 100) + "}";
                    }
                }
                result = std::string("{\"ev\":\"speakerline\",\"ok\":") + tf(ok && !apart) + ",\"speakers\":[" + l + "],\"silent\":" + jstr(!ok && which >= 0 && which < (int)ids.size() ? ids[(size_t)which] : "")
                    + (apart ? ",\"error\":\"more than 500 ms apart\"" : "") + "}";
            }
        }
        while (opened) {
            std::unique_lock<std::mutex> l(E.cmdM, std::try_to_lock);
            if (!l.owns_lock()) { if (gRoomQuit.load()) break; std::this_thread::sleep_for(std::chrono::milliseconds(10)); continue; }
            inputIdle();
            break;
        }
        NPK.working = false;
        if (!result.empty()) say(result);   // last: the answer to it is a new "cards" or "speakers"
    });
    return "\"ok\":true,\"seconds\":" + jnum(((double)was.size() + 1) * al::follow::kSlot + .3);
}
#include "speaker_room.inc"
#include "showwatch.inc"

static std::string cardLineCmd(const Msg& m) { return lineCmd(m, false); }
// {"cmd":"headeq","bands":"[[type,hz,dB,q],...]","pre":-24..0[,"cross":0..0.45]}: headphone correction, both ears alike, and crossfeed (RoomCross); none of them = none
static std::string headEqCmd(const Msg& m) {
    JValue a; std::string err; al::np::RoomSet set; al::np::RoomSet::Side s;
    if (!parseJson(m.has("bands") ? m.str("bands") : "[]", a, err) || a.t != JValue::Array || a.a.size() > (size_t)al::np::RoomEq::MOST) return "\"ok\":false,\"error\":\"bands: up to 32 of [type, hz, dB, q]\"";
    for (const JValue& b : a.a) {
        if (b.t != JValue::Array || b.a.size() != 4) return "\"ok\":false,\"error\":\"bands: up to 32 of [type, hz, dB, q]\"";
        const double t = b.a[0].num(-1), hz = b.a[1].num(0), db = b.a[2].num(99), q = b.a[3].num(0);
        if (!(t >= 0 && t <= 2) || !(hz >= 10 && hz <= 24000) || !(db >= -24 && db <= 24) || !(q >= 0.1 && q <= 20)) return "\"ok\":false,\"error\":\"a band out of range\"";
        s.bells.push_back({hz, db, q, (int)t});
    }
    const double pre = m.num("pre", 0); if (!(pre >= -24 && pre <= 0)) return "\"ok\":false,\"error\":\"pre is -24 to 0 dB\"";
    const double cross = m.num("cross", 0); if (!(cross >= 0 && cross <= 0.45)) return "\"ok\":false,\"error\":\"cross is 0 to 0.45\"";
    if (!s.bells.empty() || pre < 0) set.side.push_back(s), set.trimDb = pre;
    set.cross = cross;
    NPH.set(set, E.rate.load()); latencyFresh();
    return "\"ok\":true,\"bands\":" + std::to_string(s.bells.size());
}
static std::string headToneCmd(const Msg& m) {   // np_head.h
    if (!m.flag("on")) { NPHT.stop(); return "\"ok\":true,\"on\":false"; }
    if (NPW.working.load()) return "\"ok\":false,\"error\":\"it is measuring\"";
    NPHT.start(E.rate.load(), (int)m.num("band", 0), m.num("gain", 0), m.num("db", -32));
    return std::string("\"ok\":true,\"on\":") + tf(NPHT.on());
}
static std::string roomEqCmd(const Msg& m) {   // np_room.h; no sides = no correction
    JValue a; std::string err; al::np::RoomSet set; set.trimDb = m.num("trim", 0); set.guardHz = m.num("guard", 0);
    if (!parseJson(m.has("sides") ? m.str("sides") : "[]", a, err) || a.t != JValue::Array || a.a.size() > (size_t)al::np::RoomEq::CHANNELS) return "\"ok\":false,\"error\":\"sides: up to 8 of {bells, gain, late, phase}\"";
    if (!(set.trimDb >= -24 && set.trimDb <= 0) || !(set.guardHz == 0 || (set.guardHz >= 15 && set.guardHz <= 300))) return "\"ok\":false,\"error\":\"trim is -24 to 0 dB, guard 15 to 300 Hz\"";
    for (auto& x : a.a) {
        al::np::RoomSet::Side s; if (x.t != JValue::Object) return "\"ok\":false,\"error\":\"a side is {bells, gain, late, phase}\"";
        if (const JValue* q = x.get("gain")) s.gainDb = q->num(0);
        if (const JValue* q = x.get("late")) s.lateMs = q->num(0);
        if (!(s.gainDb >= -24 && s.gainDb <= 0) || !(s.lateMs >= 0 && s.lateMs <= al::np::RoomEq::kLatest)) return "\"ok\":false,\"error\":\"gain is -24 to 0 dB, late 0 to 100 ms\"";
        if (const JValue* q = x.get("bells")) for (auto& b : q->a) {
            if (b.t != JValue::Array || b.a.size() != 3 || s.bells.size() >= (size_t)al::room::kMostBells) return "\"ok\":false,\"error\":\"bells: up to 24 of [hz, dB, q]\"";
            const al::room::Bell v{b.a[0].num(0), b.a[1].num(0), b.a[2].num(0)};
            if (!(v.hz >= 10 && v.hz <= 22000) || !(std::fabs(v.db) <= 24) || !(v.q >= .1 && v.q <= 30)) return "\"ok\":false,\"error\":\"hz is 10 to 22000, dB -24 to 24, q 0.1 to 30\"";
            s.bells.push_back(v);
        }
        if (const JValue* q = x.get("phase")) for (auto& v : q->a) { const double p = v.num(0); if (!(std::fabs(p) < 100) || s.phase.size() >= (size_t)al::room::kPhasePoints) return "\"ok\":false,\"error\":\"phase: up to 145 angles\""; s.phase.push_back(p); }
        set.side.push_back(std::move(s));
    }
    NPQ.set(set, E.rate.load()); latencyFresh();
    return "\"ok\":true,\"sides\":" + std::to_string(set.side.size()) + ",\"laterMs\":" + jnum(E.rate.load() > 0 ? std::round(eqLead() / E.rate.load() * 1e4) / 10 : 0);
}
// alengine 0.17 (task NB, input monitoring): {"cmd":"monitor","tracks":"[{\"id\":\"t3\",\"ch\":[0,1],\"mode\":\"in\"|\"auto\",
// \"armed\":true}]","uid":"..."} the tracks that listen to the input (opened if needed, like record's); an empty list
// ends monitoring (and closes the input when nothing records).
static void lowTick(bool soon); static void lowMargin(uint32_t outBuf);   // low_buffer.inc
static std::string monitorCmd(const Msg& m, bool addOk = false) {   // task NP 25: addOk for 'vxin'
    JValue a; std::string err;
    const std::string ts = m.has("tracks") ? m.str("tracks") : "[]";
    if (!parseJson(ts, a, err) || a.t != JValue::Array) return "\"ok\":false,\"error\":\"tracks: a list of {id, ch, mode, armed}\"";
    std::vector<Eng::MonSlot> sl; const bool keep = m.flag("open", false);   // open: an Outboard takes from the input, whoever else listens
    for (auto& t : a.a) {
        Eng::MonSlot x; const std::string id = t["id"].str(), md = t["mode"].str("in");
        if (id.empty() || id.size() >= sizeof(x.id)) return "\"ok\":false,\"error\":\"a track without a usable id\"";
        if (md != "in" && md != "auto" && !(addOk && md == "add")) continue;   // "off": not listed
        if (t["gain"].t == JValue::Number) x.gain = (float)std::max(0.0, std::min(4.0, t["gain"].n));   // task NP 25
        memcpy(x.id, id.c_str(), id.size() + 1); x.mode = md == "in" ? 1 : md == "add" ? 3 : 2; x.armed = t["armed"].t == JValue::Bool ? t["armed"].b : false;
        const JValue& ch = t["ch"]; int c0 = 0, c1 = -1;
        if (ch.t == JValue::Array && !ch.a.empty()) { c0 = (int)ch.a[0].num(0); c1 = ch.a.size() > 1 ? (int)ch.a[1].num(0) : -1; } else if (ch.t == JValue::Number) c0 = (int)ch.n;
        if (c1 < 0) c1 = c0;
        if (c0 < 0 || c1 < 0 || c0 > 63 || c1 > 63) return "\"ok\":false,\"error\":\"ch: input channels from 0\"";
        x.c0 = c0; x.c1 = c1; if (sl.size() < 64) sl.push_back(x);
    }
    const bool other = !sl.empty() && !E.recRun.load() && otherInput(m);
    if (((!sl.empty() || keep) && !E.inOn.load()) || other) { Msg on; on.v["on"] = "true"; if (m.has("uid")) on.v["uid"] = m.str("uid"); const std::string r = inputCmd(on); if (r.compare(0, 9, "\"ok\":true") != 0) return r; gCxrReset.store(true); }
    if (E.inOn.load()) for (auto& x : sl) if (x.c1 >= E.input.channels && x.c0 < E.input.channels) x.c1 = x.c0;   // a one-channel microphone: both sides
    const bool rsOn = (!sl.empty() || keep) && std::fabs(E.input.rate - E.rate.load()) > 0.5;   // task CXR (alengine 1.57): converted on the input's thread, no longer refused
    if (rsOn && !E.monWant.load()) gCxrReset.store(true);
    // the table the device's thread is not reading: wait (at most 400 ms, a big buffer is 186) until it has taken the last one
    const bool live = E.isOpen.load() && E.source.load() == 4;
    for (int i = 0; i < 200 && live && E.monAck.load() != E.monGen.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const uint32_t ng = E.monGen.load() + 1; const int b = (int)(ng & 1);
    for (size_t i = 0; i < sl.size(); i++) E.monCfg[b][i] = sl[i];
    E.monCnt[b] = (int)sl.size();
    E.monWant = (!sl.empty() || keep) && E.inOn.load();
    if (E.monWant.load()) lowTick(true);   // the small buffer first
    const DeviceInfo od = outInfo(); lowMargin(od.buffer);
    E.monGen.store(ng, std::memory_order_release); frzMonitored();
    if (sl.empty() && !keep) inputIdle();
    const double rt = E.rate.load() > 0 ? E.rate.load() : 48000;
    const double in = inLate() * (rsOn && E.input.rate > 0 ? rt / E.input.rate : 1.0) + (rsOn ? CxrRs::HALF : 0) + E.monMargin.load();   // "inMs": from the microphone to the instrument
    const double lat = in + (double)od.way();
    return "\"ok\":true,\"monitoring\":" + std::to_string(sl.size()) + ",\"channels\":" + std::to_string(E.monCh.load()) + ",\"latencyMs\":" + jnum(std::round(lat * 10000.0 / rt) / 10) + ",\"inMs\":" + jnum(std::round(in * 10000.0 / rt) / 10) + ",\"resampled\":" + (rsOn ? "true" : "false") + ",\"inRate\":" + jnum(E.input.rate) + ",\"uid\":" + jstr(inUid());
}
// nobody hears, records or monitors the input any more: it closes. Capture's sound buffer gets its own device back.
static void inputIdle() {
    if (SWT.on.load() || gHear.on.load() || LTC.follow.load() || E.monWant.load() || E.recArmed.load() || E.recRun.load() || !E.inOn.load()) return;
    if (gEarWant) {   // an armed track's last seconds are kept
        if (gInUid == gEarUid) return;
        Msg on; on.v["on"] = "true"; if (!gEarUid.empty()) on.v["uid"] = gEarUid; inputCmd(on); return;
    }
    if (retroInput()) {
        if (gInUid == gRetroUid) return;
        Msg on; on.v["on"] = "true"; if (!gRetroUid.empty()) on.v["uid"] = gRetroUid; inputCmd(on); return;
    }
    gRetroIn = false; E.monCh = 0; inStop(); E.inOn = false;
}
// task NP 26 (alengine 0.98): {"cmd":"retro","sec":0..600,"peaks":B,"out":path,"n":frames}: sec sets the ring (0 = off; the
// same sec keeps it), peaks answers B peaks oldest to newest, out writes the last n frames as a 32-bit float stereo WAV.
// task RECB: "src":"mix"|"input" (with "uid", "c0", "c1": the device and its channels; the input is opened for it),
// "end":position = where the n frames stop, "since":value,"per":blocks of 128 frames = only the peaks from that value on.
// Answers also "w" (frames written; with "out" also "beat", the song's beat there while it plays), "live" (false = silence, the ring stands still) and "gen" (grows with every new ring).
static std::string retroCmd(const Msg& m) {
    const int src = m.has("src") ? (m.str("src") == "input" ? 1 : 0) : NPR.from.load();
    const int sec = m.has("sec") ? (int)std::lround(std::max(-1.0, std::min(601.0, m.num("sec", 0)))) : NPR.sec();
    if (sec < 0 || sec > 600) return "\"ok\":false,\"error\":\"sec: 0 to 600\"";
    if (src == 1 && sec > 0) {
        gRetroUid = m.has("src") ? m.str("uid") : gRetroUid;
        if (m.has("c0")) { gRetroC0 = std::max(0, std::min(63, (int)m.num("c0", 0))); gRetroC1 = std::max(0, std::min(63, (int)m.num("c1", 1))); }
        if (!E.recRun.load() && (!E.inOn.load() || gInUid != gRetroUid)) {
            Msg on; on.v["on"] = "true"; if (!gRetroUid.empty()) on.v["uid"] = gRetroUid;
            const std::string r = inputCmd(on); if (r.compare(0, 9, "\"ok\":true") != 0) return r;
        }
    }
    const bool was = retroInput();
    const double rate = src == 1 && E.input.rate > 0 ? E.input.rate : E.rate.load() > 0 ? E.rate.load() : 48000;
    if ((m.has("sec") || m.has("src")) && !NPR.listen(src, sec, rate)) return "\"ok\":false,\"error\":\"not enough memory for the sound buffer\"";
    gRetroIn = retroInput() && E.inOn.load() && gInUid == gRetroUid;
    if (was && !retroInput()) inputIdle();
    double bAt = NAN; const uint64_t wAt = m.has("out") ? NPR.at(bAt) : NPR.written();   // the song's beat only for a part to keep
    std::string r = "\"ok\":true,\"sec\":" + std::to_string(NPR.sec()) + ",\"rate\":" + jnum(rate) + ",\"fill\":" + jnum(std::round(NPR.fill() * 10000) / 10000)
        + ",\"w\":" + std::to_string(wAt) + (std::isfinite(bAt) ? ",\"beat\":" + jnum(bAt) : std::string()) + ",\"live\":" + (NPR.live() ? "true" : "false") + ",\"gen\":" + std::to_string(NPR.gen);
    auto list = [&](const std::vector<float>& P) { r += ",\"p\":["; for (size_t i = 0; i < P.size(); i++) { char t[24]; snprintf(t, sizeof t, "%s%.4g", i ? "," : "", (double)P[i]); r += t; } r += "]"; };
    if (m.has("peaks")) list(NPR.peaks((int)std::max(0.0, std::min(4000.0, m.num("peaks", 0)))));
    else if (m.has("since")) { uint64_t first = (uint64_t)std::max(0.0, m.num("since", 0)); const std::vector<float> P = NPR.since(first, std::max(1, (int)m.num("per", 1))); r += ",\"first\":" + std::to_string(first); list(P); }
    if (m.has("out")) {
        const std::string path = m.str("out"); if (path.empty()) return "\"ok\":false,\"error\":\"out: a file\"";
        const double nn = m.num("n", 0), en = m.num("end", -1); if (!std::isfinite(nn) || nn < 0) return "\"ok\":false,\"error\":\"n: frames\"";
        std::vector<float> st; double rr = rate; const size_t n = NPR.last((size_t)std::min(nn, 600.0 * 384000), st, rr, en >= 0 ? (uint64_t)en : ~0ull);
        FILE* f = fopen(path.c_str(), "wb"); if (!f) return "\"ok\":false,\"error\":" + jstr("cannot write " + path);
        recHeader(f, (uint32_t)std::llround(rr), n); const bool ok = fwrite(st.data(), sizeof(float), n * 2, f) == n * 2; fclose(f);
        if (!ok) return "\"ok\":false,\"error\":\"the disk refused the sound buffer\"";
        r += ",\"path\":" + jstr(path) + ",\"frames\":" + std::to_string(n) + ",\"fileRate\":" + jnum(rr);
    }
    return r;
}
// {"cmd":"hear","on":true[,"uid":input]}: opens the input when it is closed; "on":false closes it when nobody else uses it
static std::string hearCmd(const Msg& m) {
    if (!m.flag("on")) {
        gHear.on = false;
        inputIdle();
        return "\"ok\":true,\"on\":false";
    }
    if (gHear.x.empty()) gHear.x.assign(HearRing::N, 0.f);
    if (!E.inOn.load()) { Msg on; on.v["on"] = "true"; if (m.has("uid")) on.v["uid"] = m.str("uid"); const std::string r = inputCmd(on); if (r.compare(0, 9, "\"ok\":true") != 0) return r; }
    gHear.on.store(true, std::memory_order_release);
    return "\"ok\":true,\"on\":true,\"rate\":" + jnum(E.input.rate);
}
static std::string recordCmd(const Msg& m) {
    if (m.flag("now")) {
        if (!E.recRun.load()) return "\"ok\":false,\"error\":\"nothing is recorded\"";
        const int n = gRecAsk.fetch_add(1) + 1;
        for (int i = 0; i < 500 && gRecTold.load(std::memory_order_acquire) < n; i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (gRecTold.load() < n) return "\"ok\":false,\"error\":\"the disk is too slow\"";
        std::lock_guard<std::mutex> g(E.recM); return "\"ok\":true,\"takes\":[" + gRecNow + "]";
    }
    if (m.flag("off")) {
        E.recArmed = false;
        for (int i = 0; i < 200 && E.recOn.load() && E.inOn.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(2));   // the input's thread ends the take
        if (E.recOn.load()) { recPushEv(2, E.inW.load(), 0); E.recOn = false; }   // the input stopped calling: end it here
        E.recRun = false; if (E.recThread.joinable()) E.recThread.join();
        std::string t; { std::lock_guard<std::mutex> g(E.recM); t = E.takesJson; E.takesJson.clear(); }
        if (gRecOpened) { gRecOpened = false; inputIdle(); }
        return "\"ok\":true,\"takes\":[" + t + "],\"overruns\":" + std::to_string(E.inOverruns.load()) + ",\"frames\":" + std::to_string(E.recFrames.load()) + ",\"drop\":" + std::to_string(E.recDrop.load()) + ",\"disk\":" + std::to_string(E.recDisk.load()) + ",\"stall\":" + std::to_string(E.recStall.load()) + ",\"input\":" + std::to_string(E.recInLost.load()) + ",\"gapFrames\":" + std::to_string(E.inGapFill.load());
    }
    bounceYield();   // task W1-E
    if (exportInWay()) return "\"ok\":false,\"exporting\":true,\"error\":\"exporting\"";
    if (E.recRun.load()) return "\"ok\":false,\"error\":\"already recording: send record off first\"";
    if (NPK.calibrating.load()) return "\"ok\":false,\"error\":\"speaker calibration is running\"";
    // Capture's sound buffer may hold another device open than the one to record
    if (const bool was = E.monWant.load(); !E.inOn.load() || otherInput(m)) { if (was) gCxrReset.store(true); Msg on; on.v["on"] = "true"; if (m.has("uid")) on.v["uid"] = m.str("uid"); const std::string r = inputCmd(on); if (r.compare(0, 9, "\"ok\":true") != 0) return r; gRecOpened = true; }
    // an input at another rate than the output (a USB microphone at 44.1 kHz): the take is written at the input's own rate
    const std::string dir = m.str("dir");
    if (dir.empty()) return "\"ok\":false,\"error\":\"no folder for the takes (dir)\"";
    JValue a; std::string err;
    if (!parseJson(m.str("tracks"), a, err) || a.t != JValue::Array || a.a.empty()) return "\"ok\":false,\"error\":\"tracks: a list of {id, ch}\"";
    std::vector<Eng::RecTrack> tr;
    for (auto& t : a.a) {
        Eng::RecTrack x; x.id = t["id"].str(); x.name = t["name"].str(); const JValue& ch = t["ch"];
        if (x.id.empty()) return "\"ok\":false,\"error\":\"a track without id\"";
        int c0 = 0, c1 = -1;
        if (ch.t == JValue::Array && !ch.a.empty()) { c0 = (int)ch.a[0].num(0); c1 = ch.a.size() > 1 ? (int)ch.a[1].num(0) : -1; } else if (ch.t == JValue::Number) c0 = (int)ch.n;
        if (c1 < 0 || (E.input.channels == 1 && c0 == 0 && c1 == 1)) c1 = c0;   // mono (or a one-channel microphone): the same channel on both sides
        if (c0 < 0 || c1 < 0 || c0 >= E.input.channels || c1 >= E.input.channels) return "\"ok\":false,\"error\":" + jstr("track " + x.id + ": the input has " + std::to_string(E.input.channels) + " channels");
        x.c0 = c0; x.c1 = c1; x.early = t["early"].b; tr.push_back(x);
    }
    latencyFresh();
    E.inCap = 0;   // the input's thread writes nothing while the ring is replaced
    E.inCh = std::max(1, E.input.channels);
    std::vector<float> ring((size_t)std::max(48000.0, E.input.rate) * 4 * (size_t)E.inCh, 0.f);   // 4 s of every input channel
    E.inRing.swap(ring); E.inW = 0; E.inR = 0; E.evW = 0; E.evR = 0; E.inOverruns = 0; E.recOver0 = 0; E.recFrames = 0; E.recOn = false; E.inGapFill = 0; E.inLastNs = 0;
    E.recDrop = 0; E.recDisk = 0; E.recStall = 0; E.recInLost = 0;
    { std::lock_guard<std::mutex> g(E.recM); E.recTracks = tr;  E.recDir = dir; E.takesJson.clear(); E.recProject = m.str("project"); }
    E.inCap = E.inRing.size() / (size_t)E.inCh;
    gRecRate = E.input.rate; E.recRun = true; E.recThread = std::thread(recWriter);
    E.recArmed = true;
    return "\"ok\":true,\"armed\":" + std::to_string(tr.size()) + ",\"uid\":" + jstr(inUid()) + ",\"channels\":" + std::to_string(E.input.channels) + ",\"rate\":" + jnum(E.input.rate) + ",\"inputLatencyFrames\":" + std::to_string(E.input.latencyFrames) + ",\"outputLatencyFrames\":" + jnum(E.outLat.load());
}
