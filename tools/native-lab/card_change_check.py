"""The sound card changes while Fortuan works (the bug hunt of 31 Dec 2026). The engine on its null device, which has two cards.

    python3 tools/native-lab/card_change_check.py build/alengine build/albus [outdir]

Checks: a track listens to and records from the input that is asked for, also when another one is open already, and an input that
is not there is refused; at another rate the playhead and the loop stay at the same beat, playing and stopped; the app does not
change the rate while a take records; when somebody else does, the take ends there and plays at its own speed; a bigger buffer
gives the input more in hand; a second ASIO card does not silence the first one.
"""
import json, os, re, struct, subprocess, sys, tempfile, time
HERE = os.path.dirname(os.path.abspath(__file__)); exe, albus = sys.argv[1], sys.argv[2]
out = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else tempfile.mkdtemp()); os.makedirs(out, exist_ok=True)
sys.argv = [sys.argv[0], exe, albus, out]
src = open(os.path.join(HERE, "engine_project_test.py")).read()
g = {"__file__": os.path.join(HERE, "engine_project_test.py")}; exec(compile(src[:src.index("results = []")], "helpers", "exec"), g)
bad = [0, 0]
def check(ok, what, extra=None):
    bad[0] += 1; bad[1] += not ok
    print(("ok   " if ok else "FAIL ") + what + ("" if extra is None else "  " + json.dumps(extra)[:400]), flush=True)
r = subprocess.run([sys.executable, os.path.join(HERE, "song_check.py"), albus, os.path.join(out, "song")], capture_output=True, text=True)
if r.returncode: raise SystemExit("song_check failed: " + r.stderr[-2000:])
scene = json.load(open(os.path.join(out, "song", "song.json"))); scene["frames"] = 48000 * 40
sp = os.path.join(out, "scene.json"); json.dump(scene, open(sp, "w"))
A, B = "al-null-1", "al-null-2"; BPS = scene["bpm"] / 60
takes = os.path.join(out, "takes"); os.makedirs(takes, exist_ok=True)
E = g["Engine"](); time.sleep(0.2)
def beat(): return E.cmd(cmd="status")["beat"]
check(E.cmd(cmd="open", uid=A, rate=48000, buffer=128).get("ok"), "the card opens"); check(E.cmd(cmd="project", path=sp).get("ok"), "the song loads")

# the right input
mic = json.dumps([{"id": "pad", "ch": [0, 1], "mode": "in", "armed": True}]); rec = json.dumps([{"id": "pad", "ch": [0, 1]}])
E.cmd(cmd="input", on=True, uid=A); a = E.cmd(cmd="vxin", tracks=mic, uid=B); check(a.get("uid") == B, "a track listens to the input it asks for, not to the one that was open", a)
a = E.cmd(cmd="record", dir=takes, tracks=rec, uid=A); check(a.get("uid") == A, "a recording takes its own input too", a); E.cmd(cmd="record", off=True)
a = E.cmd(cmd="record", dir=takes, tracks=rec, uid=B); a = E.cmd(cmd="record", off=True) and E.cmd(cmd="record", dir=takes, tracks=rec, uid=""); check(a.get("uid") == A, "the default input, when another one is open", a); E.cmd(cmd="record", off=True)
a = E.cmd(cmd="record", dir=takes, tracks=rec, uid="gone"); check(not a.get("ok"), "an input that is not there: no recording from another one", a); E.cmd(cmd="record", off=True)
E.cmd(cmd="vxin", tracks="[]"); E.cmd(cmd="input", on=False)

# the place in the song at another rate
E.cmd(cmd="loop", on=True, a=8, b=16); E.cmd(cmd="play", beat=8); time.sleep(0.5); t = time.time(); b0 = beat()
E.cmd(cmd="open", uid=A, rate=96000, buffer=128); b1 = beat(); d = b1 - b0; check(-0.3 < d < (time.time() - t) * BPS + 0.3, "at 96 kHz the song goes on at the same beat", [b0, b1])
if not E.cmd(cmd="status").get("playing"): E.cmd(cmd="play", beat=8)
seen = []; t = time.time()
while time.time() - t < 9 / BPS: seen.append(beat()); time.sleep(0.05)
check(min(seen) >= 7.9 and max(seen) <= 16.1 and max(seen) > 15.5, "the loop is still the same bars", [min(seen), max(seen)])
E.cmd(cmd="loop", on=False); E.cmd(cmd="stop"); time.sleep(0.3); b0 = beat(); E.cmd(cmd="open", uid=A, rate=48000, buffer=128); check(abs(beat() - b0) < 0.01, "stopped: the playhead stays", [b0, beat()])

# the rate while a take records
def wav(p):  # a take keeps room before "fmt " for the sizes of a file over 4 GB (common/wav64.h)
    b = open(p, "rb").read(); i = b.index(b"data"); f = b.index(b"fmt "); return struct.unpack("<I", b[f + 12:f + 16])[0], struct.unpack("<I", b[i + 4:i + 8])[0] // 8
E.cmd(cmd="record", dir=takes, tracks=rec, uid=A); E.cmd(cmd="play", beat=0); time.sleep(1); a = E.cmd(cmd="open", uid=A, rate=96000, buffer=128)
check(E.cmd(cmd="status")["rate"] == 48000 and "recording" in a.get("notes", ""), "the app leaves the rate alone while a take records", a.get("notes")); E.cmd(cmd="stop"); time.sleep(0.2); E.cmd(cmd="record", off=True)
E.cmd(cmd="record", dir=takes, tracks=rec, uid=A); E.cmd(cmd="play", beat=0); time.sleep(1.5); E.cmd(cmd="null", change="rate", value=96000, id=1); time.sleep(1.5); E.cmd(cmd="stop"); time.sleep(0.2); a = E.cmd(cmd="record", off=True)
t = a["takes"][0]; sr, n = wav(t["path"]); check(sr == 48000 and 1.0 < n / sr < 2.1 and a["input"] > 0, "another program changes it: the take ends there, at its own speed", [sr, n / sr, a["input"]])
E.cmd(cmd="open", uid=A, rate=48000, buffer=128)

# a bigger buffer
x = E.cmd(cmd="vxin", tracks=mic, uid=A)["inMs"]; E.cmd(cmd="open", uid=A, rate=48000, buffer=2048); time.sleep(0.3); y = int(re.search(r'"marginFrames": (\d+)', json.dumps(E.cmd(cmd="status"))).group(1))
check(y >= 2048, "a bigger buffer: more of the input in hand", [x, y])
E.cmd(cmd="vxin", tracks="[]")

# ASIO runs one driver at a time
two = json.dumps([{"uid": B}]); E.cmd(cmd="null", change="asio", value=1, id=2); a = json.dumps(E.cmd(cmd="cards", list=two)); check("one ASIO card" not in a, "a second card with ASIO beside one without it")
E.cmd(cmd="null", change="asio", value=1, id=1); E.cmd(cmd="cards", list="[]"); a = json.dumps(E.cmd(cmd="cards", list=two)); check("one ASIO card" in a and E.cmd(cmd="status").get("open", True), "two ASIO cards: the second one says why it is silent, the first one plays on", a[:300])
E.cmd(cmd="quit"); print("%d checks, %d failed" % tuple(bad)); sys.exit(bad[1] > 0)
