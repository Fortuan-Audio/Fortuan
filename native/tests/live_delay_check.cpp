// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Call the real output callback by hand, like rest_check.cpp. No stream or driver is started.
#include <iterator>

#include "../engine/thalamus/engine.cpp"
#include "../engine/core/dev_voice.h"
#include "perform/deck.h"

namespace {
constexpr int rate = 48000;
constexpr int block = 128;
constexpr double tau = 6.283185307179586;
constexpr float audible = 1e-5f;
int failures = 0;

void check(bool pass, const std::string& name) {
    std::printf("%s %s\n", pass ? "ok  " : "FAIL", name.c_str());
    failures += !pass;
}

struct Stereo {
    explicit Stereo(int frames) : l(frames), r(frames) {}
    std::vector<float> l, r;
};

int onset(const std::vector<float>& audio, int from, int to) {
    for (int i = from; i < to; ++i)
        if (std::abs(audio[i]) > audible) return i;
    return -1;
}

void checkSound(const char* name, const Stereo& actual, const std::string& path) {
    al::Wav reference;
    std::string error;
    if (!al::wavRead(path, reference, error) || reference.sr != rate ||
        reference.ch != 2 || reference.frames() != actual.l.size()) {
        check(false, std::string(name) + " reference: " + path + " " + error);
        return;
    }
    for (int channel = 0; channel < 2; ++channel) {
        const auto& samples = channel == 0 ? actual.l : actual.r;
        double power = 0, expectedPower = 0, maxResidual = 0;
        bool finite = true;
        for (size_t i = 0; i < samples.size(); ++i) {
            const double a = samples[i], b = reference.data[i * 2 + channel];
            finite &= std::isfinite(a) && std::isfinite(b);
            power += a * a;
            expectedPower += b * b;
            maxResidual = std::max(maxResidual, std::abs(a - b));
        }
        const double level = 10 * std::log10(power / samples.size());
        const double expectedLevel = 10 * std::log10(expectedPower / samples.size());
        std::printf("     %s %c: RMS %.4f dBFS (reference %.4f), max null residual %.7g\n",
                    name, "LR"[channel], level, expectedLevel, maxResidual);
        check(finite && std::abs(level - expectedLevel) <= .02 && maxResidual <= 2e-6,
              std::string(name) + " " + "LR"[channel] + " level and sample null");
    }
}

Stereo voiceRender(double sampleRate, const std::string& settings, const std::vector<float>& input,
                   int expectedLookAhead) {
    al::RenderContext context;
    context.sampleRate = sampleRate;
    context.bpm = 120;
    al::vox::Voice device(context);
    al::JValue params;
    std::string error;
    Stereo output(static_cast<int>(input.size()));
    if (!al::parseJson(settings, params, error)) {
        check(false, "Voice Effects settings: " + error);
        return output;
    }
    device.init(params); // same first configuration as the graph
    const int reported = device.lookAhead();
    std::printf("     Voice Effects %.0f Hz %s: reports %d frames (%.3f ms)\n",
                sampleRate, settings.c_str(), reported, 1000. * reported / sampleRate);
    check(reported == expectedLookAhead, "Voice Effects delay compensation");
    for (size_t i = 0; i < input.size(); i += block) {
        context.currentFrame = static_cast<double>(i);
        const int count = static_cast<int>(std::min<size_t>(block, input.size() - i));
        device.process(input.data() + i, input.data() + i, output.l.data() + i, output.r.data() + i, count);
    }
    return output;
}

void checkVoice(const std::string& references) {
    // Each of the three ranges in both latency modes, plus the limits of Low delay.
    constexpr int rates[] = {44100, rate, 96000};
    constexpr int full[][3] = {{1357, 1038, 630}, {1477, 1129, 686}, {2954, 2259, 1371}};
    constexpr int low[] = {176, 192, 384};
    constexpr int impulseAt = 1280;
    std::vector<float> impulse(5120);
    impulse[impulseAt] = .25f;

    for (size_t sr = 0; sr < std::size(rates); ++sr) {
        auto latency = [&](const std::string& settings, int expected) {
            // Mix 0 exposes the dry alignment while leaving the selected algorithm enabled.
            const auto sound = voiceRender(rates[sr], "{\"mix\":0," + settings + "}", impulse, expected);
            const int left = onset(sound.l, 0, static_cast<int>(sound.l.size()));
            const int right = onset(sound.r, 0, static_cast<int>(sound.r.size()));
            std::printf("     Voice Effects impulse delay L/R: %d / %d frames\n",
                        left < 0 ? -1 : left - impulseAt, right < 0 ? -1 : right - impulseAt);
            auto dryMatches = [&](const std::vector<float>& audio) {
                for (int i = 0; i < static_cast<int>(audio.size()); ++i)
                    if (audio[i] != (i == impulseAt + expected ? .25f : 0.f)) return false;
                return true;
            };
            check(dryMatches(sound.l) && dryMatches(sound.r), "Voice Effects dry impulse and alignment");
        };

        for (size_t range = 0; range < std::size(full[0]); ++range) {
            const std::string setting = std::string("\"rg\":\"") + "lnh"[range] + "\"";
            latency(setting + ",\"corr\":100", full[sr][range]);
            latency(setting + ",\"corr\":100,\"live\":true", low[sr]);
        }
        for (const char* settings : {"\"pitch\":2", "\"pitch\":-12", "\"fm\":0.5", "\"ch\":\"woman\"", "\"nv\":3,\"harm\":\"uni\"",
                                     "\"nv\":3,\"harm\":\"triad\"", "\"harm\":\"played\""})
            latency(std::string("\"live\":true,") + settings, low[sr]);
        for (const char* settings : {"\"one\":true", "\"pitch\":12.01", "\"pitch\":-12.01"})
            latency(std::string("\"live\":true,") + settings, full[sr][1]);
    }

    // The effect's wet taps read a changing position during voiced sound. A lone transient
    // starts unvoiced, so the low-delay correction path has a stable first reading near 4.5 ms.
    {
        const auto sound = voiceRender(rate, R"({"live":true,"corr":100})", impulse, 192);
        const int left = onset(sound.l, 0, static_cast<int>(sound.l.size()));
        const int right = onset(sound.r, 0, static_cast<int>(sound.r.size()));
        std::printf("     Wet Voice Effects transient delay L/R: %d / %d frames\n",
                    left < 0 ? -1 : left - impulseAt, right < 0 ? -1 : right - impulseAt);
        check(std::abs(left - impulseAt - 216) <= 3 && left == right, "Voice Effects low-delay wet transient");
    }

    // Two synthetic vowel-like syllables in Natural, at 100% Mix with Low delay enabled.
    std::vector<float> phrase(20480);
    for (int note = 0; note < 2; ++note) {
        for (int i = 0; i < 8192; ++i) {
            const double p = tau * (note == 0 ? 227 : 263) * i / rate;
            const double env = std::min({1., i / 384., (8191 - i) / 768.});
            phrase[512 + note * 9728 + i] = static_cast<float>(
                env * (.22 * std::sin(p) + .09 * std::sin(2 * p) + .045 * std::sin(4 * p)));
        }
    }
    checkSound("Voice Effects phrase", voiceRender(rate, R"({"live":true})", phrase, 192),
               references + "/voice.wav");
}

struct PadSource : thal::LiveSource {
    fn::perform::Deck deck;
    bool active() const override { return deck.active(); }
    void mix(float* l, float* r, int frames, double sampleRate, int64_t ns) override {
        deck.mix(l, r, frames, sampleRate, ns);
    }
};

void checkBuffer() {
    constexpr int normal = 256;

    // Run the real buffer policy with a fixed and an automatic null output.
    E.dev = al::deviceByUid("al-null-1");
    E.rate = rate;
    E.isOpen = true;
    std::string error;
    uint32_t out = 0;
    check(E.dev != 0 && al::setDeviceBuffer(E.dev, normal, out, error) && out == normal, "null output setup");
    E.loudNs = steadyNs() - LowBuffer::QUIET;
    E.recArmed = true;
    E.steady = false;
    lowTick(false);
    check(al::deviceBuffer(E.dev) == normal, "fixed buffer stays at 256 frames when armed");

    E.steady = true;
    lowTick(false);
    const auto small = al::deviceBuffer(E.dev);
    std::printf("     Null output automatic buffer when armed: %u frames\n", small);
    check(small == block, "arming engages the 128-frame automatic buffer");

    E.recArmed = false;
    lowTick(false);
    check(al::deviceBuffer(E.dev) == normal, "disarming restores the 256-frame buffer");
    E.isOpen = false;
    E.dev = 0;
}

void checkPads(const std::string& references) {
    using namespace fn::perform;
    constexpr int frames = 2816;
    constexpr int hits[] = {128, 1152, 2176};
    auto source = std::make_shared<PadSource>();
    thal::liveSource(source);

    auto stems = std::make_shared<Stems>();
    stems->rate = rate;
    stems->frames = 4 * 24576;
    stems->stem.resize(std::size(hits));
    auto loop = std::make_shared<Loop>();
    loop->stems = stems;
    loop->song.len = 4;
    loop->song.bpm = 117.1875; // exactly 24576 frames per beat
    Learned learned;
    for (int pad = 0; pad < static_cast<int>(std::size(hits)); ++pad) {
        auto& stem = stems->stem[pad];
        stem.l.resize(stems->frames);
        stem.r.resize(stems->frames);
        for (int i = 0; i < 384; ++i) {
            const double p = tau * (430 + 230 * pad) * i / rate;
            const double env = (384 - i) / 384.;
            stem.l[hits[pad] + i] = static_cast<float>(env * .25 * std::cos(p));
            stem.r[hits[pad] + i] = static_cast<float>(env * .18 * std::cos(p + pad * .4));
        }
        loop->song.slices.push_back({pad, pad, 0, -1, hits[pad] / 24576., .125, 1});
        learned.links.push_back({pad, pad, 0, -1, 1, {pad}, {pad}});
    }
    source->deck.load(loop);
    source->deck.restore(std::move(learned));
    source->deck.band(false);
    source->deck.follow(0);
    source->deck.play(true);

    Stereo pattern(frames), meters(frames);
    const int source0 = E.source.exchange(4);   // the song stands: its output is silent, the pads are all there is
    size_t next = 0;
    for (int at = 0; at < frames; at += block) {
        if (next < std::size(hits) && hits[next] == at)
            source->deck.hit(static_cast<int>(next++), .6f, 0);
        float* output[] = {pattern.l.data() + at, pattern.r.data() + at};
        const uint64_t before = E.mrW.load();
        render(nullptr, output, 2, block);
        for (int i = 0; i < block && E.mrW.load() == before + block; ++i) {
            meters.l[at + i] = E.mrL[(before + i) & (Eng::MRN - 1)];
            meters.r[at + i] = E.mrR[(before + i) & (Eng::MRN - 1)];
        }
    }
    E.source = source0;
    check(meters.l == pattern.l && meters.r == pattern.r, "the meters and what is kept have the pads, sample for sample as heard");
    for (int hit : hits) {
        const int left = onset(pattern.l, hit, hit + block);
        const int right = onset(pattern.r, hit, hit + block);
        std::printf("     Pad hit at frame %d, first sound after L/R %d / %d frames\n",
                    hit, left < 0 ? -1 : left - hit, right < 0 ? -1 : right - hit);
        check(left == hit && right == hit, "pad sounds on the first frame of the next callback");
    }
    checkSound("Shapeshift pad pattern", pattern, references + "/pads.wav");
    thal::liveSource(nullptr);
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: allivedelaycheck <fixture-directory>\n");
        return 2;
    }
    checkVoice(argv[1]);
    checkBuffer();
    checkPads(argv[1]);
    std::printf("live_delay_check: %d failed\n", failures);
    return failures ? 1 : 0;
}
