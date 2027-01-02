"""Speaker setups in 421Thalamus (np_cards.h, docs/native-ui/speaker-setups.md): every output of a card is a speaker with its share of
the song, its level and its delay; one is found by its noise; a microphone hears when and how loud each arrives; a second card's
outputs play along. Any machine; the engine on its two null devices, each with four outputs.

    python3 tools/native-lab/np_speakers_check.py build/alengine build/albus [outdir]
"""
import json, math, os, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
exe, albus = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
base = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else tempfile.mkdtemp())
SR, CH, results = 48000, 4, []
STEP, DROP = 96, 3   # the pretend room: each output 2 ms further from the microphone and 3 dB quieter than the one before

def check(ok, what, extra=None):
    results.append(bool(ok))
    print(("ok   " if ok else "FAIL ") + what + ("" if extra is None else "  " + json.dumps(extra)[:400]), flush=True)

def engine(name, upsample=0, bits=0, **env):
    out = os.path.join(base, name); os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):
        if f.startswith("rec.wav"): os.remove(os.path.join(out, f))
    os.environ.update(env); sys.argv = [sys.argv[0], exe, albus, out]
    src = open(os.path.join(HERE, "engine_project_test.py")).read().replace('if "ev" in m: continue', 'if "ev" in m: self.events = getattr(self, "events", []) + [m]; continue')
    g = {"__file__": os.path.join(HERE, "engine_project_test.py")}; exec(compile(src[:src.index("results = []")], "helpers", "exec"), g)
    E = g["Engine"](); time.sleep(.2)
    opts = {"upsample": upsample} if upsample else {}
    if bits: opts.update(bits=bits, integer=True, exclusive=True)
    check(E.cmd(cmd="open", rate=SR, buffer=256, **opts).get("ok"), name + ": the device opens")
    if bits:
        check(f"{bits}-bit integer" in E.cmd(cmd="status").get("handedToUs", ""),
              name + ": the device receives integer PCM")
    return E, out, g["wav_floats"]

rms = lambda v: math.sqrt(sum(x * x for x in v) / max(1, len(v)))
def sine(v, hz=440.0):   # the tone in it: how loud (peak) and its phase in turns
    w = 2 * math.pi * hz / SR
    a = 2 * sum(x * math.cos(w * i) for i, x in enumerate(v)) / len(v); b = 2 * sum(x * math.sin(w * i) for i, x in enumerate(v)) / len(v)
    return math.hypot(a, b), math.atan2(a, b) / (2 * math.pi)
def turns(a, b): d = (a - b) % 1; return min(d, 1 - d)
def sp(id, ch, l=1, r=1, db=0, ms=0, uid=""): return {"id": id, "uid": uid, "ch": ch, "l": l, "r": r, "db": db, "ms": ms}
def speakers(E, v): return E.cmd(cmd="speakers", list=json.dumps(v))
def event(E, name, wait):
    t = time.time()
    while time.time() - t < wait:
        for x in getattr(E, "events", []):
            if x.get("ev") == name: E.events.remove(x); return x
        time.sleep(.05)
    return {}

E, out, wav = engine("speakers", AL_NULL_OUT_CH=str(CH), AL_NULL_RECORD_ALL="1", AL_NULL_MIC_ALL=str(STEP), AL_NULL_MIC_DROP=str(DROP), AL_NULL_PPM2="150")
t0 = time.time(); marks = {}
def mark(name): marks[name] = time.time() - t0
bad = [speakers(E, [{}]), speakers(E, [sp("a", 40)]), speakers(E, [sp("a", 0), sp("a", 1)]), speakers(E, [sp("a", 0, ms=900)]), speakers(E, [sp("a", 0, l=3)]),
       speakers(E, [sp(str(k), 0) for k in range(17)]), E.cmd(cmd="speakerline"), E.cmd(cmd="speakerfind", id="nobody")]
check(all(b.get("ok") is False for b in bad), "what makes no sense is refused", [b.get("error") for b in bad])
E.cmd(cmd="source", type="tone"); time.sleep(1.2); mark("plain")
# four speakers on the first card: left, right, both 6 dB down and 10 ms later, left turned over
FOUR = [sp("a", 0, 1, 0), sp("b", 1, 0, 1), sp("c", 2, .5, .5, -6, 10), sp("d", 3, -1, 0)]
s = speakers(E, FOUR)
check(s.get("ok") and [x["state"] for x in s["speakers"]] == ["plays"] * 4, "four speakers on one card play", s)
time.sleep(1.5); mark("four")
s = speakers(E, FOUR + [sp("e", 7), sp("f", 0, uid="al-null-2"), sp("g", 1, uid="nobody")])
check([x["state"] for x in s["speakers"]] == ["plays"] * 4 + ["off"] * 3 and all(x["error"] for x in s["speakers"][4:]), "an output or a card that is not there is named, the others play on", s["speakers"][4:])
speakers(E, FOUR); time.sleep(.3)
check(E.cmd(cmd="speakerfind", id="c", seconds=1.5).get("ok"), "which one is c"); time.sleep(.2); mark("find"); time.sleep(1.8); mark("found")
r = E.cmd(cmd="speakerline"); check(r.get("ok") and abs(r["seconds"] - 10.3) < .01, "every speaker in turn into the microphone", r)
time.sleep(.2); check(speakers(E, []).get("ok") is False and E.cmd(cmd="cardline").get("ok") is False, "one measurement at a time")
ev = event(E, "speakerline", 16); got = {x["id"]: x for x in ev.get("speakers", [])}
check(ev.get("ok") and list(got) == ["a", "b", "c", "d"], "all four were heard", ev)
if len(got) == 4:
    ms = 1000.0 * STEP / SR
    check(all(abs(got[k]["at"] - i * ms) < .05 for i, k in enumerate("abcd")), "when each arrives, its own delay taken out (ms)", [got[k]["at"] for k in "abcd"])
    check(all(abs(got[k]["level"] + i * DROP) < .3 for i, k in enumerate("abcd")), "how loud each arrives, its own level taken out (dB)", [got[k]["level"] for k in "abcd"])
    check(all(abs(got[k]["ms"] - (3 - i) * ms) < .05 and abs(got[k]["db"] + (3 - i) * DROP) < .3 for i, k in enumerate("abcd")), "what makes them arrive together and equally loud", [[got[k]["ms"], got[k]["db"]] for k in "abcd"])
    # with those, measured again: all at once, all alike
    speakers(E, [sp(k, i, 1, 1, got[k]["db"], got[k]["ms"]) for i, k in enumerate("abcd")]); time.sleep(.5)
    E.cmd(cmd="speakerline"); ev = event(E, "speakerline", 16); again = {x["id"]: x for x in ev.get("speakers", [])}
    check(ev.get("ok") and all(abs(again[k]["ms"] - got[k]["ms"]) < .05 and abs(again[k]["db"] - got[k]["db"]) < .3 for k in "abcd"), "measured again with them: the same answer", ev)
time.sleep(.5)
# a second card: two of its outputs are speakers, too
E.cmd(cmd="source", type="tone")
s = speakers(E, FOUR + [sp("f", 1, 1, 0, uid="al-null-2"), sp("g", 3, 0, 1, -6, uid="al-null-2")])
check([x["state"] for x in s["speakers"]][4:] == ["off", "off"], "a second card's speakers wait until it is switched on", s["speakers"][4:])
c = E.cmd(cmd="cards", list=json.dumps([{"uid": "al-null-2", "ms": 0, "db": 0}])); check(c.get("ok"), "the second card", c)
t = time.time(); s = {}
while time.time() - t < 5:
    s = E.cmd(cmd="speakerstat")
    if all(x["state"] == "plays" for x in s["speakers"]): break
    time.sleep(.1)
check(all(x["state"] == "plays" for x in s["speakers"]) and len(s["speakers"]) == 6, "six speakers on two cards play", s)
time.sleep(3); mark("two")
r = E.cmd(cmd="speakerline"); ev = event(E, "speakerline", 20)
check(r.get("ok") and ev.get("ok") is False and ev.get("silent") == "f", "this microphone hears only the first card: the first speaker it misses is named", ev)
time.sleep(.5); E.cmd(cmd="source", type="tone"); time.sleep(.5)
check(E.cmd(cmd="cards", list="[]").get("ok"), "the second card goes"); s = E.cmd(cmd="speakerstat")
check([x["state"] for x in s["speakers"]] == ["plays"] * 4 + ["off"] * 2, "its speakers rest, the others play on", s)
s = speakers(E, []); check(s.get("ok") and s["speakers"] == [], "no speakers again"); time.sleep(1.2); mark("none")
E.cmd(cmd="close"); E.cmd(cmd="quit"); E.p.wait(5); check(E.p.returncode == 0, "and it quits")

def rate(f): return int.from_bytes(open(os.path.join(out, f), "rb").read(28)[24:28], "little")
def chans(f): return int.from_bytes(open(os.path.join(out, f), "rb").read(24)[22:24], "little")
files = sorted((f for f in os.listdir(out) if f.startswith("rec.wav")), key=lambda f: os.path.getsize(os.path.join(out, f)))
check(len(files) >= 2 and all(chans(f) == CH for f in files), "every output was recorded", files)
one = wav(os.path.join(out, files[-1])); ch = [one[k::CH] for k in range(CH)]
def part(name, back=.9, long=.5): a = int((marks[name] - back) * SR); return [c[a:a + int(long * SR)] for c in ch]
p = part("plain"); check(abs(rms(p[0]) - .0707) < .002 and abs(rms(p[1]) - .0707) < .002 and rms(p[2]) == 0 and rms(p[3]) == 0, "without speakers: left and right on outputs 1 and 2, nothing else", [rms(x) for x in p])
p = part("four"); a = [sine(x) for x in p]
check(abs(a[0][0] - .1) < .001 and abs(a[1][0] - .1) < .001, "left on output 1, right on output 2", a)
check(abs(a[2][0] - .1 * 10 ** (-6 / 20)) < .001 and turns(a[2][1], a[0][1] - 440 * .010) < .003, "output 3: both halves, 6 dB down, 10 ms later", a[2])
check(abs(a[3][0] - .1) < .001 and turns(a[3][1], a[0][1] + .5) < .003, "output 4: the left, turned over", a[3])
p = part("find", -.15, .9); check(rms(p[2]) > .003 and rms(p[0]) < 1e-5 and rms(p[1]) < 1e-5 and rms(p[3]) < 1e-5, "found: noise from that one alone", [rms(x) for x in p])
check(max(max(map(abs, c)) for c in ch) <= .35 and all(math.isfinite(v) for v in one[::7]), "nothing loud, nothing broken", max(max(map(abs, c)) for c in ch))
p = part("none"); check(abs(rms(p[0]) - .0707) < .002 and rms(p[2]) == 0, "and afterwards left and right on outputs 1 and 2 again", [rms(x) for x in p])
two = wav(os.path.join(out, files[-2])); first = next((i for i, v in enumerate(two[1::CH]) if abs(v) > .05), 0) + SR // 2   # half a second after it came in
mid = [two[k::CH][first:first + SR // 2] for k in range(CH)]
check(abs(rms(mid[1]) - .0707) < .002 and abs(rms(mid[3]) - .0707 / 2) < .002 and rms(mid[0]) < 1e-5 and rms(mid[2]) < 1e-5, "the second card: its two speakers, the other outputs silent", [rms(x) for x in mid])

for factor, bits in ((0, 0), (2, 0), (0, 16)):
    E, out, wav = engine(f"ceiling-{factor}-{bits}", upsample=factor, bits=bits, AL_NULL_RECORD_ALL="1")
    cap = 10 ** (-24 / 20)
    check(E.cmd(cmd="listen", ceil=-24).get("ok"), "a safety ceiling below the standalone test source's level")
    check(speakers(E, [sp("lead", 2), sp("follow", 3, uid="al-null-2")]).get("ok"), "sum both sides on a separate output per card")
    check(E.cmd(cmd="cards", list=json.dumps([{"uid": "al-null-2", "ms": 0, "db": 0}])).get("ok"), "open ceiling test's follower")
    E.cmd(cmd="source", type="tone")
    time.sleep(2)
    E.cmd(cmd="close"); E.cmd(cmd="quit"); E.p.wait(5)
    files = sorted((f for f in os.listdir(out) if f.startswith("rec.wav")), key=lambda f: os.path.getsize(os.path.join(out, f)))
    check(len(files) == 2, "every channel of both cards is recorded", files)
    if len(files) == 2:
        for name, f, output, sr in (("leader", files[-1], 2, (factor or 1) * SR), ("follower", files[0], 3, SR)):
            samples = wav(os.path.join(out, f))
            routed = samples[output::CH][-sr // 2:]
            limit = math.floor(cap * 32768) / 32768 if name == "leader" and bits == 16 else cap
            low, high = min(routed), max(routed)
            check(rate(f) == sr and max(map(abs, samples)) <= limit + 1e-6
                  and low <= -limit + 1e-6 and high >= limit - 1e-6,
                  f"{name}, leader upsampling {factor}, bits {bits or 'float'}: both polarities reach the ceiling",
                  {"rate": rate(f), "min": low, "max": high})

print("%d checks, %d failed" % (len(results), results.count(False)))
sys.exit(1 if False in results else 0)
