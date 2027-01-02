// Cortex ('cortex') as an effect in a track's chain: the track's sound (mono: the mean of L and R) is what Cortex hears, as its
// microphone input is on an instrument track (native/instruments/cortex.cpp, Input "Audio"): its pitch and loudness play the
// chosen models, Mix ("Effect amount") against the dry sound, which Cortex itself delays by its tracker's latency.
// Models: a built-in one by its name ("ma" to "md"); a project's own or a downloaded one by the absolute path scene_load makes of
// "mafile" to "mdfile" ("mapath" to "mdpath", as for the instrument). Delay compensation counts the tracker's latency (Live or
// Studio) through lookAhead().
// Real-time rules: the instrument is made with the device (loading thread); settings are read only when a message arrived (pv);
// models are read on the thread that sends the settings (bring); no allocation, lock or system call in process().
#pragma once
#include <algorithm>
#include <memory>
#include "device.h"
#include "../../instruments/instrument.h"

namespace al {
namespace cortexdev {

struct Cortex : Processor {
    std::unique_ptr<inst::Instrument> I;   // null only in a tool linked without the instruments: the sound then passes
    double next = -1;
    int lastPv = -1, lat = 0;
    float m[4096];
    explicit Cortex(RenderContext& c) : I(inst::makeInstrument("cortex")) {
        if (!I) return;
        I->setText("src", "Track");   // an effect always listens to the track; "MIDI" or "Sidechain" in older settings mean the same here
        I->prepare(c.sampleRate);
    }
    void apply() {
        I->setJson(p.v);
        lat = I->latency();
    }
    void bring(const JValue& np) override { if (I) for (const auto& kv : np.o) if (kv.second.t == JValue::String) I->bringText(kv.first, kv.second.s); }
    void ready() override { if (I) { apply(); I->places(); } lastPv = pv; }
    void process(const float* L, const float* R, float* oL, float* oR, int n) override {
        if (!I) { for (int i = 0; i < n; i++) { const float l = L[i], r = R ? R[i] : l; oL[i] = l; oR[i] = r; } return; }
        if (lastPv != pv) { apply(); lastPv = pv; }
        const double at = winStart + winOff;
        if (next >= 0 && at != next) I->wake();   // the shell left it out while the input was silent
        next = at + n;
        for (int i0 = 0; i0 < n; i0 += 4096) {
            const int k = std::min(4096, n - i0);
            for (int i = 0; i < k; i++) m[i] = (float)(((double)L[i0 + i] + (R ? R[i0 + i] : L[i0 + i])) * 0.5);
            I->input(m, k); I->process(oL + i0, oR + i0, k);
        }
    }
    void flushTiny() override {}
    int drRead(float* o, uint32_t& seq) const override { return I ? I->drRead(o, seq) : 0; }
    int lookAhead() const override { return lat; }
    double tailSleepSec() const override { return 3; }   // the learned room rings out before it rests
};

}  // namespace cortexdev
}  // namespace al
