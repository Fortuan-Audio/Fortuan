"""The song's speed guard (Ilja, 31 Dec 2026: the song raced after a Bluetooth speaker changed its rate by itself).
The real engine (alengine) on the null device. Pure Python, no packages.

    python3 tools/native-lab/pace_check.py path/to/alengine

The song must move at one second per second: after a rate change nobody told about, after a told one with no app
to open the output again, and on a card that asks for more sound than its rate says.
"""
import json, os, subprocess, sys, tempfile, threading, time

exe = sys.argv[1]
results = []


def check(ok, what, extra=None):
    results.append(bool(ok))
    print(("ok   " if ok else "FAIL ") + what + ("" if ok or extra is None else "  (" + json.dumps(extra)[:600] + ")"), flush=True)


p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1)
cv = threading.Condition()
lines = []


def read():
    for line in p.stdout:
        try:
            m = json.loads(line)
        except Exception:
            continue
        with cv:
            lines.append(m)
            cv.notify_all()


threading.Thread(target=read, daemon=True).start()


def cmd(**o):
    with cv:
        n = len(lines)
    p.stdin.write(json.dumps(o) + "\n")
    p.stdin.flush()
    end = time.time() + 10
    with cv:
        while True:
            for a in lines[n:]:
                if a.get("re") == o["cmd"]:
                    return a
            if time.time() > end:
                return {"ok": False, "error": "no answer to " + o["cmd"]}
            cv.wait(0.2)


def running():
    return cmd(cmd="running")


def speed(seconds=2.0):
    """Beats the song moved per beat the tempo asks for."""
    a, ta = cmd(cmd="status"), time.monotonic()
    time.sleep(seconds)
    b, tb = cmd(cmd="status"), time.monotonic()
    return (b.get("beat", 0) - a.get("beat", 0)) / (tb - ta) / (145 / 60)


def told(did):
    with cv:
        return any(m.get("ev") == "pace" and m.get("did") == did for m in lines)


tmp = tempfile.mkdtemp()
song = os.path.join(tmp, "song.json")
notes = [{"p": 36, "s": b, "l": 0.25, "v": 1} for b in range(400)]
with open(song, "w") as f:
    json.dump({"sr": 48000, "quantum": 128, "bpm": 145, "frames": 48000 * 200, "master": 0.8, "masterFx": [],
               "nodes": [{"id": "kick", "kind": "midi", "inst": {"preset": "kick"}, "clips": [{"s": 0, "l": 400, "off": 0, "notes": notes}], "vol": 0.8, "pan": 0, "fx": []}],
               "inputs": {"@master": [{"from": "kick"}]}}, f)
# before every update (1 Jan 2027): the test song plays at its tempo on a 48 kHz card as on a 44.1 kHz one
# A 3% tolerance catches either rate mix-up. Five seconds limits the effect of status timing jitter.
o = cmd(cmd="open", uid="al-null-1", rate=48000, buffer=256)
check(o.get("ok"), "open the null output at 48 kHz", o)
o = cmd(cmd="project", path=song)
check(o.get("ok"), "a song is loaded", o)
o = cmd(cmd="play", beat=0)
check(o.get("ok"), "it plays", o)
time.sleep(0.5)   # let the device apply the jump to beat 0 before sampling status
s = speed(seconds=5.0)
check(0.97 < s < 1.03, "at its own speed at 48 kHz", s)
cmd(cmd="stop")
time.sleep(0.3)

o = cmd(cmd="open", uid="al-null-1", rate=44100, buffer=256)
check(o.get("ok"), "open the null output at 44.1 kHz", o)
o = cmd(cmd="project", path=song)
check(o.get("ok"), "a song is loaded", o)
o = cmd(cmd="play", beat=0)
check(o.get("ok"), "it plays", o)
time.sleep(0.5)   # the jump to beat 0 has happened: status no longer shows the first play's place
s = speed(seconds=5.0)
check(0.97 < s < 1.03, "at its own speed at 44.1 kHz", s)

# a change the system told about, and no app that opens the output again
cmd(cmd="null", change="rate", value=96000, id=1)
time.sleep(1.5)
r = running()
check(r.get("rate") == 96000 and r.get("songRate") == 96000, "a told rate change: the engine makes the song again by itself", r)
s = speed()
check(0.9 < s < 1.1, "and it keeps its speed", s)

# a change nobody told about
cmd(cmd="null", change="rate-quiet", value=44100, id=1)
time.sleep(2.0)
r = running()
check(r.get("rate") == 44100 and r.get("songRate") == 44100, "an untold rate change is seen and followed", r)
s = speed()
check(0.9 < s < 1.1, "and it keeps its speed", s)

# Play after an untold change: right from the first frame
cmd(cmd="stop")
time.sleep(0.3)
cmd(cmd="null", change="rate-quiet", value=96000, id=1)
cmd(cmd="play", beat=0)
r = running()
check(r.get("songRate") == 96000, "Play makes the song for the card's rate first", r)

# a card that asks for 2.75 times as much as its rate says (a Bluetooth speaker that lies)
time.sleep(1.0)
cmd(cmd="null", change="fast", value=2.75, id=1)
time.sleep(9.0)
check(told("started the output again"), "too fast: the output is started again")
check(told("made the song for the measured rate"), "still too fast: the measured rate is believed")
r = running()
s = speed()
check(0.85 < s < 1.15, "the song is back at its speed", [s, r])

p.stdin.write('{"cmd":"quit"}\n')
p.stdin.flush()
p.wait(10)
print(str(sum(results)) + " of " + str(len(results)) + " passed")
sys.exit(0 if all(results) else 1)
