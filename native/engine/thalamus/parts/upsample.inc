// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone.
// Upsampling of the live output (Settings > Audio, 29 Dec 2026): 'open' takes "upsample" (0 off, 2, 4, 8, or -1 = the highest up to 8
// that the card takes) and "upsampleFilter" (see dsp/al_hqsrc.h). "rate" stays the ENGINE's rate: the
// song, the meters and every number of frames the engine says or takes are at that rate, and the card is opened at a multiple of it.
// The filters sit in the streams (common/live_rate.h); this file chooses the factor, sets the card's rate and buffer and puts both back
// when upsampling ends, the output is closed or another one opens. Without "upsample" nothing here runs.
//   Without a rate ("follow the device") the engine keeps the rate the card had; from 176.4 kHz up it takes 44.1 or 48 kHz.
//   A factor the card does not take, or with which it loses channels: the next lower one; none: as without it, and "note" says why.
//   Inputs of a card that runs faster come in at its rate and are brought back to the engine's (DownStage). While a take is recorded
//   from the card that plays, its rate stays as it is.
//   Another program changes the card's rate: the filters end in that moment and the engine goes on at the new rate ("outside":true);
//   the next 'open' decides anew.
//   More cards (np_cards.h) follow at their own rates; only the one that leads is upsampled.
struct UpLive {
    std::atomic<bool> asked{false};
    std::atomic<bool> outside{false};
    std::atomic<double> ms{0};                                // the filter's delay, for any thread (thal::upsampleMs)
    // the rest under the device lock
    int want = 0; std::string note; bool inputToo = false;    // inputToo: the input ran through the DownStage when the rate changed from outside
    uint32_t dev = 0; double rate = 0; uint32_t buffer = 0;   // the card whose rate was raised, and what it had before
} gUp;
static int upF() { return E.stream.up.factor(); }
static uint32_t upDown(uint32_t frames) { const int f = upF(); return f < 2 ? frames : (frames + (uint32_t)f - 1) / (uint32_t)f; }   // frames of the open output in the engine's
// the open output as the engine sees it: at its own rate, the filter's delay in it
static DeviceInfo outInfo() {
    DeviceInfo d = E.dev ? deviceInfo(E.dev) : DeviceInfo(); const int f = upF(); const double use = E.cycleUse.load(std::memory_order_relaxed);
    if (use < 1) d.early = (uint32_t)std::lround((1 - use) * d.buffer);
    if (f < 2) return d;
    const double all = (double)(d.latency + d.safetyOffset + d.streamLatency + d.buffer + (uint32_t)E.stream.up.latency()) / f;
    d.early /= (uint32_t)f; d.buffer = upDown(d.buffer); d.bufferMin = upDown(d.bufferMin); d.bufferMax /= (uint32_t)f; d.safetyOffset /= (uint32_t)f; d.streamLatency /= (uint32_t)f; d.rate /= f;
    d.latency = (uint32_t)std::max(0.0, std::round(all) - d.buffer - d.safetyOffset - d.streamLatency);
    return d;
}
static uint32_t outBuffer() { return upDown(deviceBuffer(E.dev)); }
static void inAsk() { E.input.down.ask(upF(), E.rate.load()); }   // before every start of the input
static bool upWish(const Msg& m, int& want, al::dsp::HqPreset& p, std::string& bad) {
    const double w = m.num("upsample", 0); const std::string f = m.str("upsampleFilter"); p = al::dsp::HqPreset::reference; want = 0;
    if (w != 0 && w != 2 && w != 4 && w != 8 && w != -1) { bad = "upsample is 0, 2, 4, 8 or -1 (the highest)"; return false; }
    if (!f.empty() && (!al::dsp::hqPresetById(f, p) || !al::dsp::hqPresetInfo(p).live)) {
        bad = "Unknown output upsampling filter: " + f;
        return false;
    }
    want = (int)w; return true;
}
static bool upCan(const DeviceInfo& d, double r) {
    if (std::fabs(d.rate - r) < 0.5) return true;
    if (!d.rateSettable) return false;
    for (double x : d.rates) if (std::fabs(x - r) < 0.5) return true;
    for (auto& x : d.rateRanges) if (r >= x.first - 0.5 && r <= x.second + 0.5) return true;
    return false;
}
static std::string upKhz(double r) { return jnum(std::round(r / 10) / 100) + " kHz"; }
// The card's own rate and buffer again. Device lock held, its stream stopped
static void upLeave() {
    if (gUp.dev && gUp.rate > 0 && deviceThere(gUp.dev)) {
        double r = 0; uint32_t b = 0; std::string e;
        if (deviceRate(gUp.dev) != gUp.rate) setDeviceRate(gUp.dev, gUp.rate, r, e);
        if (gUp.buffer && deviceBuffer(gUp.dev) != gUp.buffer) setDeviceBuffer(gUp.dev, gUp.buffer, b, e);
    }
    gUp.dev = 0; gUp.rate = 0; gUp.buffer = 0; gUp.ms = 0;
}
// 'open' with the device lock held and the stream stopped: sets the card's rate and answers the factor. 1 = not upsampled: `rate` then is what
// the usual way sets (0 = leaves the card alone)
static int upOpen(uint32_t dev, double& rate, int want, int before) {
    UpLive& U = gUp; U.want = want; U.note.clear(); U.outside = false;
    if (!want && !U.dev) return 1;
    const DeviceInfo d = deviceInfo(dev);
    if (E.recRun.load() && E.inOn.load() && E.input.dev == dev && (before > 1 || want)) {   // a take keeps the clock it began with
        U.note = "a recording runs on this sound card, so its rate stays as it is until the output is opened again";
        if (before > 1) return before;
        return 1;
    }
    if (!want) { if (!(rate > 0)) rate = U.rate; if (U.buffer && deviceBuffer(dev) != U.buffer) { uint32_t b = 0; std::string e; setDeviceBuffer(dev, U.buffer, b, e); } U.dev = 0; U.rate = 0; U.buffer = 0; return 1; }
    const bool ours = U.dev == dev; const double home = ours ? U.rate : d.rate; const uint32_t homeBuffer = ours ? U.buffer : d.buffer;
    double base = rate > 0 ? rate : home;
    if (!(rate > 0) && base > 96000.5) while (base > 48000.5) base /= 2;
    const bool fixed = !(rate > 0) && !d.rateSettable;   // the system decides the card's rate (Windows' shared mode): the engine takes its part of it
    const bool wireless = d.transport.rfind("Bluetooth", 0) == 0 || d.transport == "AirPlay"; double top = d.rate; std::string err; bool lost = false;
    for (double x : d.rates) top = std::max(top, x);
    for (auto& x : d.rateRanges) top = std::max(top, x.second);
    for (int f = wireless || !(base > 0) ? 1 : want < 0 ? 8 : want; f >= 2; f /= 2) {
        if (fixed && d.rate / f > 44099.5) base = d.rate / f;
        if (!upCan(d, base * f)) continue;
        double now = deviceRate(dev); std::string e;
        if (std::fabs(now - base * f) > 0.5 && !setDeviceRate(dev, base * f, now, e)) { err = e; continue; }
        const DeviceInfo a = deviceInfo(dev);
        if (a.outChannels < d.outChannels || a.inChannels < d.inChannels) { lost = true; continue; }   // many interfaces have fewer channels at high rates
        U.dev = dev; U.rate = home; U.buffer = homeBuffer;
        if (want > f) U.note = lost ? "with a higher rate this sound card has fewer channels, so " + std::to_string(f) + "\u00d7 runs" : (!d.rateSettable ? "the computer's sound settings hold this sound card at " : "this sound card goes up to ") + upKhz(top) + ", so " + std::to_string(f) + "\u00d7 runs";
        else if (d.transport == "ALSA shared") U.note = "the computer's sound server may convert it back: choose the sound card itself as the output";
        return f;
    }
    U.note = wireless ? "a wireless output has a rate of its own, so nothing is upsampled"
        : lost ? "with a higher rate this sound card has fewer channels, so nothing is upsampled"
        : !d.rateSettable ? "the computer's sound settings decide this sound card's rate (" + upKhz(d.rate) + " now), so Fortuan can't raise it. Set " + upKhz(base * 2) + " or more there to upsample"
        : !err.empty() ? "this sound card did not take a higher rate (" + err + "), so nothing is upsampled"
        : "this sound card takes no multiple of " + upKhz(base) + " (it goes up to " + upKhz(top) + "), so nothing is upsampled";
    if (!(rate > 0)) rate = home;
    if (ours) { uint32_t b = 0; std::string e; if (homeBuffer) setDeviceBuffer(dev, homeBuffer, b, e); U.dev = 0; U.rate = 0; U.buffer = 0; }
    return 1;
}
// the buffer of an upsampled card when none was chosen: as long in time as the one it had
static void upBuffer(uint32_t dev) {
    if (!gUp.buffer || !(gUp.rate > 0)) return;
    const DeviceInfo d = deviceInfo(dev); uint32_t take = (uint32_t)std::lround(gUp.buffer * d.rate / gUp.rate), now = 0; std::string e;
    if (d.bufferMax && d.bufferMax >= d.bufferMin) take = std::min(std::max(take, d.bufferMin), d.bufferMax);
    if (take != d.buffer) setDeviceBuffer(dev, take, now, e);
}
// The card does not run at the rate the filters were made for (another program changed it): they end now, the caller sets E.rate. Device lock held
static void upLost(double r) {
    if (upF() < 2) return;
    gUp.inputToo = E.input.down.on(); gUp.ms = 0;
    E.stream.up.off(); E.stream.up.ask(1, E.stream.up.preset()); E.input.down.off();
    gUp.outside = true; gUp.rate = r; gUp.note = "another program set the sound card to " + upKhz(r) + ", so upsampling ended";
}
static std::string upJson() {   // device lock held
    const int f = upF(); const double r = E.dev ? deviceRate(E.dev) : 0;
    return "\"upsample\":{\"asked\":" + std::to_string(gUp.want) + ",\"runs\":" + std::to_string(f) + ",\"filter\":" + jstr(al::dsp::hqPresetInfo(E.stream.up.preset()).id) + ",\"deviceRate\":" + jnum(r)
        + ",\"ms\":" + jnum(f > 1 && r > 0 ? std::round(E.stream.up.latency() / r * 1e5) / 100 : 0) + ",\"over\":" + std::to_string(f > 1 ? E.stream.up.over.load() : 0) + ",\"outside\":" + tf(gUp.outside.load()) + ",\"note\":" + jstr(gUp.note) + "}";
}
