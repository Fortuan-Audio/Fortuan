// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "../engine/mix/howl_guard.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

using namespace al::howl;

static int probing(const Detector& detector) {
    const auto cuts = detector.settings();
    for (int i = 0; i < notchSlots; ++i) if (cuts[i].db == probeDb) return i;
    return -1;
}

static Setting firstCut(const Detector& detector) { return detector.settings()[0]; }

static void check(bool good, const char* message) {
    if (!good) { std::fprintf(stderr, "%s\n", message); std::exit(1); }
}

class Rig {
public:
    explicit Rig(double sampleRate) : rate(sampleRate), delay(static_cast<size_t>(std::lround(rate * (6. / hz)))) {}
    static constexpr double hz = 1125;
    const double rate;
    float loopGain = 1.08f;
    float voiceHarmonic = 0;
    double songDbPerSecond = 0;
    std::vector<Event> events;
    int probes = 0;
    Detector detector;
    void excite() { seedAt = frame; }

    // A resonant acoustic path, propagation delay, mic, Fortuan monitor,
    // speaker, then back through the same acoustic path. The synth is mixed
    // beside the monitor after its notch.
    void run(double seconds, float songLevel, float voiceLevel, bool monitored, bool returning,
             bool analyze = true, bool narrowVoice = false) {
        const double w = 2 * pi * hz / rate, alpha = std::sin(w) / 24;
        const double b = alpha / (1 + alpha), a1 = -2 * std::cos(w) / (1 + alpha), a2 = (1 - alpha) / (1 + alpha);
        for (int q = 0; q < int(seconds * rate / quantum); ++q) {
            const int probe = probing(detector);
            for (int i = 0; i < quantum; ++i, ++frame) {
                const double t = frame / rate, envelope = std::min(1., t);
                const double phase = 2 * pi * (218 * t + .17 * std::sin(2 * pi * 5 * t));
                // Vibrato, strong harmonics and a rising sung-note envelope.
                const float voice = voiceLevel * envelope * (narrowVoice ? std::sin(w * frame) + voiceHarmonic * std::sin(2 * w * frame) :
                    std::sin(phase) + .55 * std::sin(2 * phase) + .25 * std::sin(3 * phase));
                const float seed = seedAt >= 0 && frame - seedAt < rate / 4 ? .00002 * std::sin(w * frame) : 0.;
                const int k = frame % delay.size();
                const double acoustic = returning ? delay[k] * loopGain + seed : 0;
                const double band = b * acoustic + z1;
                z1 = z2 - a1 * band; z2 = -b * acoustic - a2 * band;
                const float mic = static_cast<float>(band) + voice;
                const double swell = songDbPerSecond > 0 ? std::min(1., .05 * std::pow(10., songDbPerSecond * t / 20)) : envelope;
                const float synth = songLevel * swell * std::sin(w * frame);
                dry[i * inputs + 2] = mic;
                float speaker = monitored ? mic : 0.f;
                for (auto& f : notches) if (f.active()) speaker = f.tick(speaker);
                speaker += synth;
                delay[k] = std::clamp(speaker, -.3f, .3f);
                out[i] = delay[k];
            }
            if (analyze) feed.push(1, 1u << 2, rate, dry.data(), last.data(), last.data(), quantum, lastProbe);
            last = out;
            lastProbe = probe;
            feed.pop([&](const Window& f) {
                const auto before = detector.settings();
                detector.run(f, {}, [&](Event e) { events.push_back(e); });
                const auto cuts = detector.settings();
                for (int i = 0; i < notchSlots; ++i) {
                    if (cuts[i].db != before[i].db)
                        notches[i].set(cuts[i], rate, before[i].db == probeDb ? quickRelease : .6);
                }
                if (probing(detector) >= 0 && probe < 0) ++probes;
            });
        }
    }

private:
    static constexpr int quantum = 128;
    int frame = 0, seedAt = -1, lastProbe = -1;
    double z1 = 0, z2 = 0;
    std::vector<float> delay;
    std::array<float, quantum * inputs> dry{};
    std::array<float, quantum> out{}, last{};
    Feed feed;
    std::array<Notch, notchSlots> notches;
};

static void loop(double rate) {
    auto rig = std::make_unique<Rig>(rate);
    rig->excite();
    rig->run(2.5, 0, 0, true, true);
    check(rig->events.size() >= 2, "growing closed-loop howl was missed");
    const auto warn = rig->events[0], cut = rig->events[1];
    check(warn.action == Action::Warn && warn.cut.db == 0, "the warning must precede any cut");
    check(cut.action == Action::Cut && cut.cut.db == -6, "first cut must be -6 dB");
    check(cut.cut.input == 2 && std::abs(cut.cut.hz - Rig::hz) < 4, "wrong input or frequency");
    rig->run(4, 0, 0, true, false);
    check(std::any_of(rig->events.begin(), rig->events.end(), [](const Event& e) { return e.action == Action::Release; }),
          "quiet monitor never released");
    check(firstCut(rig->detector).db == 0, "notch depth did not return to zero");
    rig->excite();
    bool returned = false;
    for (int i = 0; i < 20 && !returned; ++i) {
        rig->run(.1, 0, 0, true, true);
        returned = rig->events.back().action == Action::Return;
    }
    check(returned, "a returning howl did not restore the notch");
    rig->run(1.8, 0, 0, true, false);
    check(firstCut(rig->detector).db < 0, "a returning howl must hold the cut longer");
}

static void checkNoCut(const Rig& rig, const char* message) {
    check(rig.probes > 0, "the narrow source must exercise the gain probe");
    check(std::all_of(rig.events.begin(), rig.events.end(), [](const Event& e) { return e.action == Action::Warn; }), message);
}

static void notes() {
    auto rig = std::make_unique<Rig>(48000);
    rig->loopGain = .65f;
    rig->run(4, .08f, 0, true, true);
    checkNoCut(*rig, "a rising synth spilling into a live mic triggered a cut");

    for (float harmonic : {0.f, .1f}) {
        rig = std::make_unique<Rig>(48000);
        rig->loopGain = .65f;
        rig->voiceHarmonic = harmonic;
        rig->run(4, 0, .08f, true, true, true, true);
        checkNoCut(*rig, "a swelling whistle-like or flute-like note at the mic triggered a cut");
    }

    rig = std::make_unique<Rig>(48000);
    rig->loopGain = .88f;
    rig->run(4, .018f, 0, true, true);
    checkNoCut(*rig, "a synth spill that settles during the probe triggered a cut");

    rig = std::make_unique<Rig>(48000);
    rig->run(4, 0, .08f, true, false);
    check(rig->events.empty(), "a held sung note triggered the guard");
}

static void steadyLoop() {
    auto rig = std::make_unique<Rig>(48000);
    rig->excite();
    rig->run(2, 0, 0, true, true, false);
    rig->run(1.5, 0, 0, true, true);
    check(rig->events.size() >= 2 && rig->events[0].action == Action::Warn && rig->events[1].action == Action::Cut,
          "an already ringing acoustic loop must warn and cut");
}

static void continuedGrowth(bool matched) {
    Detector detector;
    auto f = std::make_unique<Window>();
    f->rate = 48000; f->size = 4096; f->mask = 1u;
    int deepest = 0, cuts = 0;
    for (int step = 0; step < 28; ++step) {
        f->probe = probing(detector);
        const double gain = f->probe >= 0 ? .0001 : std::min(.7, .001 * std::pow(1.31, step));
        for (int i = 0; i < f->size; ++i) {
            const double phase = 2 * pi * Rig::hz * (step * f->size + i) / f->rate;
            f->samples[0][i] = static_cast<float>(gain * std::sin(phase));
            f->samples[inputs][i] = f->samples[inputs + 1][i] =
                static_cast<float>(gain * std::sin(phase + (matched ? .5 : step * 2.4)));
        }
        detector.run(*f, {}, [&](Event e) {
            if (e.action == Action::Cut || e.action == Action::Deepen) ++cuts;
            deepest = std::min(deepest, e.cut.db);
        });
    }
    if (matched) check(deepest == -18 && cuts == 5, "a persistent howl must deepen in steps and stop at -18 dB");
    else check(cuts == 0, "an incoherent input and speaker tone must never cut");
}

static void droppedWindow() {
    constexpr int size = 4096;
    auto feed = std::make_unique<Feed>();
    auto dry = std::make_unique<std::array<float, size * inputs>>();
    std::array<float, size> speaker{};
    Detector detector;
    int warnings = 0, cuts = 0;
    const auto push = [&](int step, int frames) {
        const int probe = probing(detector);
        const double gain = probe >= 0 ? .0001 : .01 * std::pow(1.35, step);
        for (int i = 0; i < size; ++i) {
            const double phase = 2 * pi * Rig::hz * (step * size + i) / 48000;
            (*dry)[i * inputs] = static_cast<float>(gain * std::sin(phase));
            speaker[i] = static_cast<float>(gain * std::sin(phase + .5));
        }
        feed->push(1, 1u, 48000, dry->data(), speaker.data(), speaker.data(), frames, probe);
    };
    const auto drain = [&] {
        while (feed->pop([&](const Window& f) {
            detector.run(f, {}, [&](Event e) {
                if (e.action == Action::Warn) ++warnings;
                if (e.action == Action::Cut) ++cuts;
            });
        })) {}
    };
    for (int step = 0; step < 4; ++step) push(step, size);  // the fourth window cannot fit
    drain();
    check(warnings == 1, "the first three contiguous windows must warn");
    for (int step = 4; step < 7; ++step) push(step, size);
    drain();
    check(warnings == 2 && cuts == 0, "a dropped window must break confirmation");
    for (int step = 7; step < 10; ++step) push(step, size);
    drain();
    check(probing(detector) >= 0 && cuts == 0, "fresh contiguous windows must start a gain probe");
    feed->reset();
    push(10, size);
    drain();
    check(probing(detector) < 0 && cuts == 0, "a monitor gap must cancel an unfinished probe");

    for (int step = 0; step < 6; ++step) { push(step, size); drain(); }
    check(probing(detector) >= 0, "a new probe must start after the gap");
    for (int step = 6; step < 9; ++step) push(step, size);
    drain();
    check(cuts == 1, "a drop during the gain probe must confirm a cut");

    push(0, size / 2);
    feed->reset();
    push(0, size / 2);
    check(!feed->pop([](const Window&) {}), "samples from before a monitor gap must not complete a window");
    push(0, size / 2);
    check(feed->pop([&](const Window& f) {
        check(!f.continuous && f.epoch == 1, "the first whole window after a gap must break evidence in the same epoch");
        detector.run(f, {}, [](Event) {});
    }), "the feed must resume after a full new window");
    check(firstCut(detector).db == -6, "a feed gap must preserve an active cut");
}

static void simultaneousTones() {
    Detector detector;
    auto f = std::make_unique<Window>();
    f->rate = 48000;
    f->size = 4096;
    f->mask = 1u;
    std::vector<Event> events;
    const auto run = [&](float first, float second, float nearby, int step) {
        f->probe = probing(detector);
        if (f->probe == 0) first *= .01f;
        if (f->probe == 1) second *= .01f;
        for (int i = 0; i < f->size; ++i) {
            const double t = 2 * pi * (step * f->size + i) / f->rate;
            f->samples[0][i] = first * std::sin(Rig::hz * t) + second * std::sin(1500 * t) +
                              nearby * std::sin((Rig::hz + 46.875) * t);
            f->samples[inputs][i] = f->samples[inputs + 1][i] = f->samples[0][i];
        }
        detector.run(*f, {}, [&](Event e) { events.push_back(e); });
    };
    for (int step = 0; step < 9; ++step) run(step == 0 ? .01f : .08f, 0, 0, step);
    check(firstCut(detector).db == -6 && std::abs(firstCut(detector).hz - Rig::hz) < 4,
          "a tone that rises in two windows must still cut");
    for (int step = 9; step < 18; ++step) run(.08f, .01 * std::pow(1.35, step - 9), 0, step);
    const auto cuts = detector.settings();
    check(cuts[0].db < 0 && cuts[1].db < 0 && std::abs(cuts[1].hz - 1500) < 4,
          "a second tone on the same input must cut while the first notch is held");
    check(std::any_of(events.begin(), events.end(), [](const Event& e) {
        return e.action == Action::Warn && std::abs(e.cut.hz - 1500) < 4;
    }), "the second tone must warn before it is cut");
    for (int step = 18; step < 38; ++step) run(.03f, .08f, .03f, step);
    check(firstCut(detector).db == 0 && detector.settings()[1].db < 0,
          "a notch must release when its bin is no longer prominent, even above the silence floor");
}

// Short synthetic notes heard on a mic and on its monitor. The speaker
// copy is coherent and delayed, just as it would be in a real monitor path.
template<class Sample>
static void monitoredNote(double rate, Sample sample, const char* message, bool expectProbe = false) {
    Detector detector;
    std::array<Notch, notchSlots> monitor;
    bool probed = false;
    auto f = std::make_unique<Window>();
    f->rate = rate;
    f->size = rate > 64000 ? 8192 : 4096;
    f->mask = 1u;
    for (int step = 0; step < 32; ++step) {
        const auto cuts = detector.settings();
        for (int i = 0; i < notchSlots; ++i) monitor[i].set(cuts[i], rate);
        f->probe = probing(detector);
        probed |= f->probe >= 0;
        for (int i = 0; i < f->size; ++i) {
            const double t = (step * f->size + i) / rate;
            f->samples[0][i] = sample(t);
            float heard = sample(t - .004);
            for (auto& m : monitor) if (m.active()) heard = m.tick(heard);
            f->samples[inputs][i] = heard;
            f->samples[inputs + 1][i] = .7f * f->samples[inputs][i];
        }
        detector.run(*f, {}, [&](Event e) { check(e.cut.db == 0, message); });
    }
    if (expectProbe) check(probed, "the crescendo must reach the monitor test");
}

static void swellingNotes(double rate) {
    const auto swell = [](double t) { return std::clamp(t / 1.2, 0., 1.); };
    monitoredNote(rate, [&](double t) {
        const double phase = 2 * pi * 661.2 * t + .17 * std::sin(2 * pi * 4.7 * t);
        return .12 * swell(t) * (std::sin(phase) + .08 * std::sin(2 * phase) + .035 * std::sin(3 * phase));
    }, "a flute crescendo triggered a cut");
    monitoredNote(rate, [&](double t) {
        return .16 * swell(t) * std::sin(2 * pi * 706.4 * t);
    }, "a swelling sine lead triggered a cut");
    monitoredNote(rate, [&](double t) {
        if (t <= 0) return 0.;
        const double phase = 2 * pi * 440 * t;
        const double tine = .65 * std::exp(-t / .22) * std::sin(2 * pi * 7.01 * 440 * t);
        return .20 * swell(t) * std::exp(-t / 2) * std::sin(phase + tine);
    }, "a Rhodes note under a volume swell triggered a cut");
    monitoredNote(rate, [&](double t) {
        const double phase = 2 * pi * 231.7 * t + .02 * std::sin(2 * pi * 6 * t);
        const double breath = .95 + .05 * std::cos(2 * pi * 2.5 * t);
        return .16 * swell(t) * breath * (std::sin(phase) + .12 * std::sin(2 * phase) + .06 * std::sin(3 * phase));
    }, "a tuned vocal swelling on a soft vowel triggered a cut");

    // Constant dB per second is exponential amplitude growth. Exercise
    // independent mic sound and a synth heard through a stable acoustic loop.
    for (double dbPerSecond : {6., 12., 24.}) {
        monitoredNote(rate, [&](double t) {
            const double level = std::min(.16, .01 * std::pow(10., dbPerSecond * t / 20));
            const double phase = 2 * pi * 661.2 * t;
            return level * (std::sin(phase) + .08 * std::sin(2 * phase));
        }, "a dB-linear vocal crescendo triggered a cut", true);

        auto rig = std::make_unique<Rig>(rate);
        rig->loopGain = .65f;
        rig->songDbPerSecond = dbPerSecond;
        rig->run(4, .14f, 0, true, true);
        check(std::none_of(rig->events.begin(), rig->events.end(), [](const Event& e) { return e.cut.db < 0; }),
              "exponential synth spill into a stable loop triggered a cut");
    }
}

static void frequencyFloor() {
    for (double hz : {110., 117., 119., 120., 120.1, 123., 127.}) {
        Detector detector;
        auto f = std::make_unique<Window>();
        f->rate = 48000; f->size = 4096; f->mask = 1u;
        int warnings = 0, cuts = 0;
        for (int step = 0; step < 12; ++step) {
            f->probe = probing(detector);
            for (int i = 0; i < f->size; ++i) {
                const double t = (step * f->size + i) / f->rate;
                const double phase = 2 * pi * hz * t;
                const double gain = f->probe >= 0 ? .001 : .005 * std::exp(3.2 * t);
                f->samples[0][i] = gain * std::sin(phase);
                f->samples[inputs][i] = f->samples[inputs + 1][i] = gain * std::sin(phase + .5);
            }
            detector.run(*f, {}, [&](Event e) {
                if (e.action == Action::Warn) ++warnings;
                if (e.action == Action::Cut) ++cuts;
            });
        }
        if (hz < 120) check(warnings == 0 && cuts == 0, "a tone below 120 Hz was detected");
        else check(warnings == 1 && cuts == 1, "a growing tone at or above 120 Hz was missed");
    }
}

static void watchOnly() {
    auto rig = std::make_unique<Rig>(48000);
    rig->detector.watchOnly = true;
    rig->excite();
    rig->run(2.5, 0, 0, true, true);
    check(rig->probes == 0, "watching must not dip the monitor");
    for (const auto& cut : rig->detector.settings()) check(cut.db == 0, "watching must not cut");
    check(rig->events.size() == 2 && rig->events[0].action == Action::Warn && rig->events[1].action == Action::Would,
          "watching must warn, then say once that it would have cut");
}

static void notch() {
    Notch filter;
    filter.set({1200, 0, -6}, 48000);
    double at = 0, beside = 0;
    for (int i = 0; i < 48000; ++i) {
        const double phase = 2 * pi * i / 48000;
        const float y = filter.tick(std::sin(1200 * phase) + std::sin(1800 * phase));
        if (i >= 24000) { at += y * std::sin(1200 * phase); beside += y * std::sin(1800 * phase); }
    }
    check(std::abs(at / 12000 - std::pow(10., -.3)) < .01, "centre attenuation differs from -6 dB");
    check(std::abs(beside / 12000 - 1) < .01, "the notch attenuated a nearby note");
    for (int i = 0; i < 10; ++i) filter.tick(std::sin(2 * pi * 1200 * i / 48000));
    Notch held = filter;
    filter.set({}, 48000, quickRelease);
    const float next = filter.tick(1);
    check(std::abs(next - held.tick(1)) < .001f && std::abs(next - 1) > .3f,
          "release must keep the filter state and start from its current mix");
    for (int i = 0; i < 12000; ++i) filter.tick(std::cos(2 * pi * 1200 * i / 48000));
    check(!filter.active() && filter.tick(.5f) == .5f, "release must fade back to the dry monitor");
}

static void peakCeiling() {
    PeakCeiling ceiling;
    const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    float left[] = {.25f, 4.f, -.25f, nan, 0.f};
    float right[] = {-.25f, -2.f, -8.f, .25f, inf};
    ceiling.process(left, right, 5, 48000, true);
    check(left[0] == .25f && right[0] == -.25f, "a quiet stereo frame must pass untouched");
    check(left[1] == PeakCeiling::level && right[1] == -.5f * left[1], "the first peak must be limited with linked gain");
    check(right[2] == -PeakCeiling::level && left[2] == right[2] / 32, "the ceiling must also catch negative peaks");
    check(left[3] == 0 && std::isfinite(right[3]) && right[4] == 0, "non-finite output must become silence");
    const float afterPeak = right[3];
    check(afterPeak < .05f, "gain must recover gradually after a peak");
    for (int i = 0; i < 48000; ++i) {
        left[0] = right[0] = .25f;
        ceiling.process(left, right, 1, 48000, true);
    }
    check(left[0] == .25f && right[0] == .25f, "the ceiling must recover to unity");

    left[0] = 4;
    ceiling.process(left, right, 1, 48000, true);
    left[0] = right[0] = .25f;
    ceiling.process(left, right, 1, 96000, true);
    check(left[0] == .25f && right[0] == .25f, "a new sample rate must reset ceiling gain");
    left[0] = 4;
    ceiling.process(left, right, 1, 96000, true);
    left[0] = -2; right[0] = 2;
    ceiling.process(left, right, 1, 96000, false);
    check(left[0] == -right[0] && right[0] > PeakCeiling::level / 2 && right[0] < .252f,
          "bypassing the ceiling must start a linked gain ramp");
    for (int i = 0; i < 96000; ++i) {
        const float was = right[0];
        left[0] = -2; right[0] = 2;
        ceiling.process(left, right, 1, 96000, false);
        check(left[0] == -right[0] && right[0] >= was && right[0] - was < .001f,
              "bypass gain must rise smoothly to unity in both channels");
        if (i == 5758) check(std::abs(right[0] - (2 - (2 - PeakCeiling::level / 2) / std::exp(1.))) < .001,
                            "bypass release must follow the sample rate");
    }
    check(left[0] == -2 && right[0] == 2, "the ceiling must eventually bypass");
    left[0] = right[0] = .25f;
    ceiling.process(left, right, 1, 96000, true);
    check(left[0] == .25f && right[0] == .25f, "re-enabled ceiling kept stale gain");
}

int main() {
    loop(48000);
    loop(96000);
    steadyLoop();
    notes();
    watchOnly();
    swellingNotes(48000);
    swellingNotes(96000);
    frequencyFloor();
    peakCeiling();
    continuedGrowth(true);
    continuedGrowth(false);
    droppedWindow();
    simultaneousTones();
    notch();
    std::puts("Howl guard: warning, cut limits, release, recurrence, held notes, coherence and window gaps passed");
}
