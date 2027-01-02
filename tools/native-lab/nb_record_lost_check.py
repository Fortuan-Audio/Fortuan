"""Recording when the input or the disk hangs: what comes after the hang still lies under the song where it was played.
The engine on its null device, whose input hears its output (see nb_record_check.py, whose helpers this takes).

    python3 tools/native-lab/nb_record_lost_check.py build/alengine build/albus [outdir]
"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
REC = open(os.path.join(HERE, "nb_record_check.py")).read()
exec(compile(REC[:REC.index("E = Engine(); time.sleep(0.2)")], "nb_record_check.py", "exec"))
exec(compile(REC[REC.index("def best_offset("):REC.index("for t in tk:\n    pth")], "nb_record_check.py", "exec"))

def placed(t, ref, fb, what):
    """both ends of a take lie under the song to within 1 ms"""
    x = wav_floats(t["path"]); sf = int(round((t["beat"] - fb) * FPB)); n = len(x) // 2
    for end, a in (("start", 0), ("end", n - 26000)):
        if a < 0: check(False, "%s: the take is long enough" % what, n); return
        off, err = best_offset(x[2 * a:], sf + a, ref)
        check(off is not None and err < 1e-4 and abs(off) <= 48, "%s: its %s is under the song to within 1 ms" % (what, end), {"offsetFrames": off, "err": err, "beat": t["beat"], "frames": n})

E = Engine(); time.sleep(0.2)
E.cmd(cmd="open", rate=48000, buffer=128); E.cmd(cmd="project", path=sp)
refp = os.path.join(out, "lostref.wav"); E.cmd(timeout=120, cmd="bounce", out=refp, **{"from": 2}, to=24, tail=0); REF = wav_floats(refp)
d = os.path.join(out, "lost"); os.makedirs(d, exist_ok=True)
E.cmd(cmd="input", on=True)
def take(before, secs, **hang):
    """one play from beat 2 with a hang in it; the takes"""
    E.cmd(cmd="project", path=sp)
    E.cmd(cmd="record", dir=d, tracks=json.dumps([{"id": "v", "ch": [0, 1]}]))
    if before: E.cmd(cmd="play", beat=2); time.sleep(before); E.cmd(cmd="rectest", **hang)
    else: E.cmd(cmd="rectest", **hang); E.cmd(cmd="play", beat=2)
    time.sleep(secs); E.cmd(cmd="stop"); time.sleep(0.15)
    return E.cmd(timeout=15, cmd="record", off=True)
o = take(1.0, 4.6, holdMs=3200); tk = o.get("takes", [])   # longer than the 2 s of silence the ring takes in
check(len(tk) == 2, "an input silent for 3.2 s: one take before it, one after it", [(t["beat"], t["frames"]) for t in tk])
for i, t in enumerate(tk): placed(t, REF, 2, "silent input, take %d" % (i + 1))
o = take(0, 1.6, holdMs=500); tk = o.get("takes", [])
check(len(tk) == 1, "an input that is silent when the song starts: one take", len(tk))
for t in tk: placed(t, REF, 2, "silent at the start")
o = take(0.8, 7.2, diskMs=5200); tk = o.get("takes", [])
check(len(tk) == 2 and o.get("overruns", 0) > 0 and o.get("disk") == 1, "a disk that hangs for 5.2 s: counted once, one take before it, one after it", {"takes": [(t["beat"], t["frames"]) for t in tk], "overruns": o.get("overruns"), "disk": o.get("disk")})
for i, t in enumerate(tk): placed(t, REF, 2, "hanging disk, take %d" % (i + 1))
E.cmd(cmd="quit")
bad = [w for ok, w in results if not ok]
print("%d checks, %d failed" % (len(results), len(bad)))
sys.exit(1 if bad else 0)
