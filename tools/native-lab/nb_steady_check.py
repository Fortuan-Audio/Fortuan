"""Steady timing (Ilja's pick S15): a played note sounds a fixed moment after it was played, whatever moment of the sound card's
buffer it came in. Any machine; the engine on its null device, its output recorded.

    python3 tools/native-lab/nb_steady_check.py build/alengine build/albus [buffer] [soon]

Plays 40 kicks at uneven times and compares the spacing of what sounds with the spacing of what was played.
"""
import json, os, statistics, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
exe, albus, BUF = sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 256
ARGS = list(sys.argv)
out = tempfile.mkdtemp()
sys.argv = [sys.argv[0], exe, albus, out]
src = open(os.path.join(HERE, "engine_project_test.py")).read()
g = {"__file__": os.path.join(HERE, "engine_project_test.py")}; exec(compile(src[:src.index("results = []")], "helpers", "exec"), g)
Engine, wav_floats, REC = g["Engine"], g["wav_floats"], g["REC"]
r = subprocess.run([sys.executable, os.path.join(HERE, "song_check.py"), albus, os.path.join(out, "song")], capture_output=True, text=True)
if r.returncode: raise SystemExit("song_check failed: " + r.stderr[-2000:])
scene = json.load(open(os.path.join(out, "song", "song.json")))
SR = 48000
scene["frames"] = SR * 30
for n in scene["nodes"]: n["fx"] = []; n["notes"] = []
sp = os.path.join(out, "scene.json"); json.dump(scene, open(sp, "w"))
E = Engine(); time.sleep(0.2)
if not (E.cmd(cmd="open", rate=SR, buffer=BUF).get("ok") and E.cmd(cmd="project", path=sp).get("ok")): raise SystemExit("the engine did not open")
E.cmd(cmd="play", beat=0); time.sleep(0.05); E.cmd(cmd="stop"); time.sleep(0.5)
SOON = len(ARGS) > 4 and ARGS[4] == "soon"   # Even timing off: how much sooner, and how uneven
if SOON: E.cmd(cmd="played", even=False)
def say(**o): E.p.stdin.write(json.dumps(o) + "\n"); E.p.stdin.flush()
hits, t = [], time.monotonic() + 0.3
for i in range(40):
    while time.monotonic() < t: pass
    hits.append(time.monotonic()); say(cmd="live", n="kick", t="on", p=36, v=1.0)
    time.sleep(0.03); say(cmd="live", n="kick", t="off", p=36)
    t += 0.45 + (i * 7919 % 97) / 97 * 0.011
time.sleep(0.6); print(json.dumps(E.cmd(cmd="status").get("live"))); E.cmd(cmd="quit"); time.sleep(0.5)
L = wav_floats(REC)[0::2]
on, k = [], 0
while k < len(L):
    if abs(L[k]) > 0.02: on.append(k); k += int(0.35 * SR)
    else: k += 1
on = on[-len(hits):] if len(on) == len(hits) + 1 else on   # the song itself, before the notes
if len(on) != len(hits): print("FAIL %d notes sound, %d were played" % (len(on), len(hits))); sys.exit(1)
d = [o / SR * 1000 - h * 1000 for o, h in zip(on, hits)]; m = statistics.median(d)
off = sorted(abs(x - m) for x in d)
print("buffer %d: a note is off its place by %.2f ms in the middle, %.2f ms for 9 of 10, %.2f ms at most" % (BUF, off[len(off) // 2], off[int(len(off) * .9)], off[-1]))
d.sort(); print("from key to sound, against the smallest buffer's clock: %.2f ms on average, %.2f ms at most" % (statistics.mean(d), d[int(len(d) * .9)]))
if SOON: sys.exit(0)
ok = off[int(len(off) * .9)] < (0.5 if BUF / SR <= 0.008 else BUF / SR * 1000 - 8 + 0.5)   # notes wait 8 ms at most, a larger buffer keeps the rest; a tenth may be the test computer itself being late
print("ok   the spacing stays as it was played" if ok else "FAIL the spacing moved"); sys.exit(0 if ok else 1)
