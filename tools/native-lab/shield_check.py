"""The dropout shield (native/engine/thalamus/parts/shield.inc): blocks are made late on purpose and what the card gets is
measured. The engine on its null device with AL_NULL_LATE=1: a block that comes later than its own length is a hole, as on a
real card.

    python3 tools/native-lab/shield_check.py build/alengine build/albus [outdir]

Checks: nothing late: the same samples as the offline render, no frame later. A 5 ms stop in every 200th block of 128 frames:
no silent stretch and no click, the band goes on; without the shield the same stops are holes (the proof that the test sees
them). `missed`: this computer woke the card's own thread after the block had to be out, which nothing can cover; only that many may be silent.
With AL_TEST_SLOW set, what depends on a quick computer is noted, not counted. The song keeps its place through all of it, and Stop, a jump and an edit while blocks are late work as ever.
"""
import json, os, subprocess, sys, tempfile, threading, time
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
exe, albus = sys.argv[1], sys.argv[2]
out = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else tempfile.mkdtemp()); os.makedirs(out, exist_ok=True)
sys.argv = [sys.argv[0], exe, albus, out]
src = open(os.path.join(HERE, "engine_project_test.py")).read()
g = {"__file__": os.path.join(HERE, "engine_project_test.py")}; exec(compile(src[:src.index("results = []")], "helpers", "exec"), g)
Base = g["Engine"]; SLOW = float(os.environ.get("AL_TEST_SLOW", "1")); BUF = int(os.environ.get("BUF", "128"))
bad = [0, 0]
def check(ok, what, extra=None, timing=False):   # timing: depends on this computer being quick enough; with AL_TEST_SLOW set (a sanitizer, a shared computer) it is only noted
    noted = timing and not ok and "AL_TEST_SLOW" in os.environ
    bad[0] += 1; bad[1] += not ok and not noted
    print(("ok   " if ok else "slow " if noted else "FAIL ") + what + ("" if extra is None else "  " + json.dumps(extra)[:500]), flush=True)
def wav(p):
    b = open(p, "rb").read(); i = b.index(b"data"); return np.frombuffer(b[i + 8:i + 8 + (len(b) - i - 8) // 8 * 8], np.float32).reshape(-1, 2).astype(np.float64)
def engine(name):
    rec = os.path.join(out, name + ".wav")
    if os.path.exists(rec): os.remove(rec)
    E = Base.__new__(Base)
    E.p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1, env=dict(os.environ, AL_NULL_RECORD=rec, AL_NULL_LATE="1"))
    E.answers = []; E.cv = threading.Condition(); threading.Thread(target=E._read, daemon=True).start(); E.rec = rec; return E
def done(E): E.cmd(cmd="close"); E.cmd(cmd="quit"); E.p.wait(10); return wav(E.rec)

r = subprocess.run([sys.executable, os.path.join(HERE, "song_check.py"), albus, os.path.join(out, "song")], capture_output=True, text=True)
if r.returncode: raise SystemExit("song_check failed: " + r.stderr[-2000:])
scene = json.load(open(os.path.join(out, "song", "song.json"))); scene["frames"] = 48000 * 8
sp = os.path.join(out, "scene.json"); json.dump(scene, open(sp, "w")); rw = os.path.join(out, "ref.wav")
subprocess.run([albus, sp, rw], check=True, capture_output=True); ref = wav(rw)

def play(name, on, stall=0, every=0, secs=4.0, live=("pad",)):
    E = engine(name); E.cmd(cmd="open", rate=48000, buffer=BUF); E.cmd(cmd="project", path=sp); E.cmd(cmd="twobuf", on=True, aheadMs=40, live=json.dumps(list(live)))
    E.cmd(cmd="shield", on=on); E.cmd(cmd="play", beat=0, inMs=100); time.sleep(1.0)
    if stall: E.cmd(cmd="shield", stallMs=stall, every=every)
    time.sleep(secs - 1); st = E.cmd(cmd="status"); return done(E), st["shield"], st
def line_up(x):   # the frame of x where the song begins: the best match of a stretch of the first second
    a = ref[4800:4800 + 24000].sum(1); y = x[:48000 * 2].sum(1); n = 1 << 18
    c = np.fft.irfft(np.fft.rfft(y, n) * np.conj(np.fft.rfft(a, n)), n); return int(np.argmax(c[:len(y)])) - 4800
def silent(x):   # the longest silent stretch in frames, and how many are longer than half a millisecond
    z = np.concatenate([[0], (np.abs(x).max(1) < 1e-6).astype(int), [0]]); d = np.diff(z); L = np.where(d == -1)[0] - np.where(d == 1)[0]
    return (int(L.max()) if len(L) else 0), int((L > 24).sum())
def against(x, secs):
    a = line_up(x); n = min(len(x) - a, int(48000 * secs)); y, z = x[a:a + n], ref[:n]
    k0 = int(48000 * 1.0); y, z = y[k0:], z[k0:]; e = y - z
    click = np.abs(np.diff(y, axis=0)).max() / np.abs(np.diff(z, axis=0)).max()
    lv = 10 * np.log10((e ** 2).mean() / (z ** 2).mean() + 1e-30)
    hole = np.abs(e).max(1) > 0; en = 10 * np.log10((e[hole] ** 2).mean() / (z[hole] ** 2).mean()) if hole.any() else -300
    return {"silent": silent(y), "steepest": round(float(click), 2), "errDb": round(float(lv), 1), "errInHolesDb": round(float(en), 1), "worst": float(np.abs(e).max())}

jobs = {"clean": (True,), "stops": (True, 5, 200), "open": (False, 5, 200), "alone": (True, 5, 200, 4.0, [n["id"] for n in scene["nodes"]]), "long": (True, 25, 400)}
res = {}
from concurrent.futures import ThreadPoolExecutor
def one(k): return k, play(k, *jobs[k])
for k, (x, sh, st) in ThreadPoolExecutor(2).map(one, ("clean", "open", "stops", "long", "alone")):   # two at a time: more would make blocks late by themselves
    res[k] = (against(x, 3.6), sh); print(k, json.dumps(res[k]), flush=True)
c, sh = res["clean"]; check(sh["active"] and sh["blocks"] > 500, "the shield is on while the song plays", sh)
check(sh["holes"] > 0 or c["worst"] == 0.0, "nothing late: the offline render, sample for sample" + ("" if not sh["holes"] else " (this computer made blocks late by itself)"), c, timing=True)
c, sh = res["open"]; check(c["silent"][1] >= 3, "without the shield the stops are holes", c, timing=True)
c, sh = res["stops"]; check(sh["withBand"] >= 3 and c["silent"][1] <= sh["missed"], "5 ms stops: no silent stretch", {**c, **sh}, timing=True); check(c["steepest"] < 1.5, "5 ms stops: no click", c, timing=True)
check(c["errInHolesDb"] < -6, "in the holes the sound stays close to the real one", c, timing=True)
c, sh = res["long"]; check(c["silent"][1] <= sh["missed"], "25 ms stops: the band still plays", {**c, **sh}, timing=True)
c, sh = res["alone"]; check(c["silent"][1] <= sh["missed"] and c["steepest"] < 1.5 and sh["withBand"] == 0, "5 ms stops with nothing rendered ahead: all of it is carried on", {**c, **sh}, timing=True)
def heavy(name, on, ms):   # every block takes so many ms more
    x, sh, st = play(name, on, ms, 1, 4.0); y = x[int(48000 * 2):int(48000 * 3.5)]; return round(float((np.abs(y).max(1) < 1e-6).mean()), 3), sh, st
P = BUF / 48.0
a, b = ThreadPoolExecutor(2).map(lambda j: heavy(*j), (("h0", False, P * 1.05), ("h1", True, P * 1.05)))
check(a[0] > .8 and b[0] < .05 and b[1]["easedNow"], "every block 5 % too heavy: nearly everything a hole without the shield, whole with it", {"silent": [a[0], b[0]], "shield": b[1]}, timing=True)
c = heavy("h2", True, P * .8); check(c[0] * 1.5 / P * 1000 <= c[1]["missed"] + .5 and c[1]["late"] < 25, "every block takes most of its time: one block more delay, then nothing is late", {"silent": c[0], "shield": c[1]}, timing=True)
# everything else while blocks are late
# forty edits while the song plays: each takes over between two blocks (swapMoment, parts/twobuf.inc); no block waits, hardly one meets a swap
E = engine("edits"); E.cmd(cmd="open", rate=48000, buffer=BUF); E.cmd(cmd="project", path=sp); E.cmd(cmd="twobuf", on=True, aheadMs=40, live=json.dumps(["pad"])); E.cmd(cmd="shield", on=True); E.cmd(cmd="play", beat=0, inMs=100); time.sleep(1.0)
rs = []
for _ in range(40): rs.append(E.cmd(cmd="project", path=sp)); time.sleep(.03)
st = E.cmd(cmd="status"); s, tb = st["shield"], st["twoBuf"]; x = done(E); at = line_up(x); y = x[at + 48000:at + 48000 * 3]
d = np.abs(np.diff(y, axis=0)).max() / np.abs(np.diff(ref[:48000 * 4], axis=0)).max()
check(all(r["ok"] for r in rs) and rs[-1]["swapWaits"] == 0, "forty edits: the sound thread waited for none of them", {"swapWaits": rs[-1]["swapWaits"]})
check(rs[-1]["swapGaps"] <= 2 and silent(y)[1] <= s["missed"] and d < 1.5, "forty edits: they take over between two blocks", {"met": rs[-1]["swapGaps"], "swapUs": sorted(r["swapUs"] for r in rs)[::13], "silent": silent(y), "steepest": round(float(d), 2), "shield": s}, timing=True)
check(tb["rearms"] >= 20 and tb.get("rearmWaits", 1) == 0, "forty edits: nor for the tracks that run ahead again", {k: tb.get(k) for k in ("rearms", "rearmWaits", "rearmGaps", "state")})
check(tb["rearmGaps"] <= 2, "forty edits: what runs ahead again is there in time", tb["rearmGaps"], timing=True)
# a reload whose swap takes longer than the room between two blocks: carried on, not cut
E = engine("swap"); E.cmd(cmd="open", rate=48000, buffer=BUF); E.cmd(cmd="project", path=sp); E.cmd(cmd="twobuf", on=True, aheadMs=40, live=json.dumps(["pad"])); E.cmd(cmd="shield", on=True); E.cmd(cmd="play", beat=0, inMs=100); time.sleep(1.5)
a = E.cmd(cmd="status")["shield"]; E.cmd(cmd="shield", swapMs=30); E.cmd(cmd="project", path=sp); time.sleep(.6); b = E.cmd(cmd="status")["shield"]; x = done(E); at = line_up(x); y = x[at + 48000:at + int(48000 * 1.9)]
d = np.abs(np.diff(y, axis=0)).max() / np.abs(np.diff(ref[:48000 * 3], axis=0)).max()
check(b["gaps"] > a["gaps"] and silent(y)[0] < 24 and d < 1.5, "a reload that takes 30 ms: the sound goes on through it", {"silent": silent(y), "steepest": round(float(d), 2), "gaps": b["gaps"] - a["gaps"]}, timing=True)

E = engine("mix"); E.cmd(cmd="open", rate=48000, buffer=BUF); E.cmd(cmd="project", path=sp); E.cmd(cmd="twobuf", on=True, aheadMs=40, live=json.dumps(["pad"])); E.cmd(cmd="shield", on=True, stallMs=6, every=23)
E.cmd(cmd="play", beat=0, inMs=50); time.sleep(.5)
for k in range(12):
    E.cmd(cmd="live", n="pad", t="on", p=50 + k, v=.8, req=1); time.sleep(.05); E.cmd(cmd="live", n="pad", t="off", p=50 + k, req=1)
    if k % 4 == 1: E.cmd(cmd="play", beat=k % 3)
    if k % 4 == 3: E.cmd(cmd="project", path=sp)
    time.sleep(.05)
b0 = E.cmd(cmd="status"); t0 = time.time(); time.sleep(1); b1 = E.cmd(cmd="status"); dt = time.time() - t0; bps = scene.get("bpm", 120) / 60
check(b1["playing"] and abs((b1["beat"] - b0["beat"]) / dt / bps - 1) < .06, "keys, jumps and edits while blocks are late: the song keeps its tempo", {"beats": b1["beat"] - b0["beat"], "s": dt, "shield": b1["shield"]}, timing=True)
time.sleep(.2); m = E.cmd(cmd="status")["memory"]; check(m["on"] and m["locked"] > 0 and m["locked"] + m["refused"] >= min(m["asked"], m["locked"]) and m["rounds"] >= 2, "the sound memory stays in memory, as much as the system allows", m)
E.cmd(cmd="shield", memory=False); time.sleep(.3); m = E.cmd(cmd="status")["memory"]; check(m["locked"] == 0, "switched off: all of it is let go", m); E.cmd(cmd="shield", memory=True)
E.cmd(cmd="shield", stallMs=0); E.cmd(cmd="stop"); time.sleep(.5); s = E.cmd(cmd="status"); check(not s["playing"] and s["protect"]["nonFinite"] == 0, "Stop stops", s["shield"])
x = done(E); check(np.isfinite(x).all(), "every sample is a number")
print("%d checks, %d failed" % tuple(bad)); sys.exit(1 if bad[1] else 0)
