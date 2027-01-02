"""Your playing in the engine, played live: a knob goes where the hand once put it. Any machine; the engine on its null device.

    python3 tools/native-lab/nb_hands_check.py build/alengine build/albus [outdir]

The pad's volume has learned one place for hard playing. Nobody plays: the volume is the lane's. Hard live notes: it goes to the
learned place by itself, without a jump. The notes end: what was learned stays, and nothing is not a number.
"""
import json, os, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
exe, albus = sys.argv[1], sys.argv[2]
out = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else tempfile.mkdtemp())
os.makedirs(out, exist_ok=True)
REC = os.path.join(out, "rec.wav")
sys.argv = [sys.argv[0], exe, albus, out]
src = open(os.path.join(HERE, "engine_project_test.py")).read()
g = {"__file__": os.path.join(HERE, "engine_project_test.py")}; exec(compile(src[:src.index("results = []")], "helpers", "exec"), g)
Engine, wav_floats = g["Engine"], g["wav_floats"]

results = []
def check(ok, what, extra=None):
    results.append(bool(ok))
    print(("ok   " if ok else "FAIL ") + what + ("" if extra is None else "  " + json.dumps(extra)[:400]), flush=True)

r = subprocess.run([sys.executable, os.path.join(HERE, "song_check.py"), albus, os.path.join(out, "song")], capture_output=True, text=True)
if r.returncode: raise SystemExit("song_check failed: " + r.stderr[-2000:])
scene = json.load(open(os.path.join(out, "song", "song.json")))
BPM = scene["bpm"]; FPB = 48000 * 60 / BPM
for n in scene["nodes"]: n["vol"] = 1 if n["id"] == "pad" else 0
scene["masterFx"] = []; scene["master"] = 1; scene["frames"] = int(FPB * 8)
pp = os.path.join(out, "pad.json"); json.dump(scene, open(pp, "w"))

def run(ex):
    for f in os.listdir(out):
        if f.startswith("rec.wav"): os.remove(os.path.join(out, f))
    E = Engine(); time.sleep(.2)
    E.cmd(cmd="open", rate=48000, buffer=128); E.cmd(cmd="project", path=pp)
    a = E.cmd(cmd="auto", list=json.dumps([{"n": "pad", "k": "vol", "b": .8, "pts": [], "map": [0, 1], "mods": [{"t": "hands", "rl": 60, "mo": .8, "ex": ex, "d": 1, "on": "pad"}]}]))
    check(a.get("ok") and a.get("lanes") == 1 and not a.get("missing"), "the engine takes it", a)
    E.cmd(cmd="reset")
    for k in range(12):                      # hard live notes, the song stands
        E.cmd(cmd="live", n="pad", t="on", p=60, v=1, req=100 + k); time.sleep(.12)
        E.cmd(cmd="live", n="pad", t="off", p=60, req=200 + k); time.sleep(.03)
    st = E.cmd(cmd="status"); check(st.get("protect", {}).get("nonFinite", 1) == 0, "every number is a number")
    time.sleep(.3); E.cmd(cmd="close"); E.cmd(cmd="quit"); E.p.wait(5)
    x = wav_floats(REC)[0::2]
    i0 = next((i for i, s in enumerate(x) if abs(s) > 1e-5), 0)
    lev = lambda a, b: (sum(s * s for s in x[i0 + int(a * 48000):i0 + int(b * 48000)]) / ((b - a) * 48000)) ** .5
    return lev(.02, .14), lev(1.2, 1.75)

p0, p1 = run([])
q0, q1 = run([.6, 1, .43, .8, 0, .1])   # many, hard, this high, held four fifths of the time: as played above
check(p1 > 1e-4, "live notes sound while the song stands", [round(p0, 5), round(p1, 5)])
check(q1 < p1 * .35, "hard playing takes the volume to the learned place", [round(q0, 5), round(q1, 5), round(q1 / p1, 3)])
print(json.dumps({"passed": sum(results), "of": len(results)}))
sys.exit(0 if all(results) else 1)
