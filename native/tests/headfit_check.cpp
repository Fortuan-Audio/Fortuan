// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Headphone correction's sums (dsp/al_headfit.h): made-up headphones, speakers and ears; what is matched must take the ears out.
//   alheadfitcheck     (exit 0 = every check passed)
#include "../dsp/al_headfit.h"
#include <cstdio>
#include <string>

using namespace al;

static int gFails = 0;
static void check(bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); if (!ok) ++gFails; }

int main() {
    const auto bands = head::readBands("l 105 6 0.7;p 3000 -4 2;h 10000 -5 0.7;nonsense;p 0 1 1;");
    check(bands.size() == 3 && bands[0].type == 1 && bands[1].type == 0 && bands[2].type == 2, "a line of the catalogue is read, junk left out");
    check(std::fabs(head::curveDb(bands, 25) - 6) < 0.7 && std::fabs(head::curveDb(bands, 3000) + 4) < 0.8 && head::peakDb(bands) > 5, "its curve: shelf, cut and peak");

    // headphones with a dip and a bump, speakers that are flat but for 1 dB, a listener with odd ears
    const std::vector<room::Bell> phones = {{250, 4, 1.0}, {4000, -5, 1.4}}, speakers = {{125, 1, 1}};
    const double ears[head::kBands] = {30, 18, 9, 3, 0, -2, -8, 9, 17, 12};
    head::Matches on, off;
    std::array<double, head::kBands> g{}, s{};
    for (int i = 0; i < head::kBands; ++i) {
        g[(size_t)i] = -(head::curveDb(phones, head::kHz[i]) - head::curveDb(phones, 1000)) + ears[i];
        s[(size_t)i] = -(head::curveDb(speakers, head::kHz[i]) - head::curveDb(speakers, 1000)) + ears[i];
    }
    check(head::wanted(on, off) == std::array<double, head::kBands>{}, "nothing matched, nothing changed");
    on.add(g); off.add(s);
    const auto w = head::wanted(on, off);
    double worst = 0;
    for (int i = 0; i < head::kBands; ++i) worst = std::max(worst, std::fabs(w[(size_t)i] - (head::curveDb(speakers, head::kHz[i]) - head::curveDb(speakers, 1000) - head::curveDb(phones, head::kHz[i]) + head::curveDb(phones, 1000))));
    check(worst < 1e-9, "with speakers the ears drop out");
    const auto fit = head::bellsFor(w);
    worst = 0;
    for (int i = 0; i < head::kBands; ++i) worst = std::max(worst, std::fabs(head::curveDb(fit, head::kHz[i]) - w[(size_t)i]));
    check(worst < 0.6, "the bells do what was asked, worst " + std::to_string(worst) + " dB");

    head::Matches only; std::array<double, head::kBands> avg{};
    for (int i = 0; i < head::kBands; ++i) avg[(size_t)i] = head::equalLoudness(i) - head::equalLoudness(head::kRef);
    only.add(avg);
    double most = 0;
    for (double v : head::wanted(only, {})) most = std::max(most, std::fabs(v));
    check(most < 1e-9, "average ears on flat headphones ask for nothing without speakers");
    check(head::equalLoudness(0) - head::equalLoudness(head::kRef) > 10 && head::equalLoudness(6) < head::equalLoudness(head::kRef), "average hearing: bass needs more, 4 kHz less");
    {
        head::Lav m;
        check(!m.ready(), "nothing measured with a microphone");
        for (int e = 0; e < 2; ++e) for (int i = 0; i < head::kBands; ++i) m.phones[e][(size_t)i] = -20 + 3 * e, m.speakers[e][(size_t)i] = -35;
        m.speakers[0][6] = -31; m.speakers[0][0] = -20;
        m.hasPhones[0] = true;
        check(!m.ready(), "headphones alone say nothing");
        m.hasSpeakers[0] = true;
        check(std::fabs(m.wanted()[6] - 4) < 1e-9 && m.wanted()[0] == 0 && m.wanted()[head::kRef] == 0, "speakers minus headphones, not in the bass");
        m.hasPhones[1] = m.hasSpeakers[1] = true;
        check(std::fabs(m.wanted()[6] - 2) < 1e-9, "two ears are averaged");
    }
    check(std::fabs(head::loudnessDb({})) < 1e-9 && std::fabs(head::loudnessDb({{20, 6, 0.7, 2}}) - 6) < 0.2, "loudness: nothing changes nothing, 6 dB everywhere is 6 dB");
    { const double b = head::loudnessDb({{60, 6, 0.7, 1}}), t = head::loudnessDb({{2000, 6, 0.7, 2}}); check(b > 0.2 && b < t && t < 6, "bass counts less than treble, and neither for all of it"); }
    std::printf("%d failed\n", gFails);
    return gFails ? 1 : 0;
}
