# SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
# SPDX-License-Identifier: GPL-3.0-or-later
# Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
"""The microphone that listens along during a show, through the whole engine on the pretend device (docs/native-ui/listening-mic.md).
    python3 tools/native-lab/np_showwatch_check.py build/alengine build/albus OUT"""
import json, os, random, struct, sys, time
from pathlib import Path

here = Path(__file__).resolve().parent
os.environ.update(AL_NULL_OUT_CH="2", AL_NULL_MIC_ALL="96", AL_NULL_MIC_DROP="3")
source = (here / "engine_project_test.py").read_text().split("results = []", 1)[0]
source = source.replace('if "ev" in m: continue', 'if "ev" in m: self.events = getattr(self, "events", []) + [m]; continue')
helpers = {"__file__": str(here / "engine_project_test.py")}
exec(compile(source, helpers["__file__"], "exec"), helpers)
e, rate, bad = helpers["Engine"](), 48000, 0


def check(ok, label, actual=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + label, "" if ok else actual, flush=True)


def wait(want, seconds):
    """The first report that fits, and all that came before it."""
    end, seen = time.monotonic() + seconds, []
    while time.monotonic() < end:
        while getattr(e, "events", []):
            x = e.events.pop(0)
            if x["ev"] == "showwatch":
                seen.append(x)
                if want(x):
                    return x, seen
        time.sleep(0.05)
    return None, seen


def song(seconds):
    rnd, low, data = random.Random(4), [0.0, 0.0], bytearray()
    for i in range(seconds * rate):
        beat = 1.0 if (i % 24000) < 6000 else 0.35
        for c in range(2):
            white = rnd.uniform(-1, 1)
            low[c] += (white - low[c]) * 0.1
            data += struct.pack("<f", (low[c] * 0.5 + white * 0.05) * beat)
    wav = Path(helpers["out"]) / "show.wav"
    wav.write_bytes(struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + len(data), b"WAVE", b"fmt ", 16, 3, 2, rate, rate * 8, 8, 32, b"data", len(data)) + data)
    scene = Path(helpers["out"]) / "show.json"
    scene.write_text(json.dumps({"sr": rate, "quantum": 128, "bpm": 120, "frames": seconds * rate, "nodes": [{"id": "song", "kind": "audio", "in": str(wav), "vol": 1, "pan": 0}], "inputs": {"@master": [{"from": "song"}]}}))
    return scene


def speakers(db):
    return e.cmd(cmd="speakers", list=json.dumps([{"id": "l", "ch": 0, "l": 1, "r": 0, "db": db}, {"id": "r", "ch": 1, "l": 0, "r": 1, "db": db}]))


try:
    check(e.cmd(cmd="showwatch", on=True).get("ok") is False, "without an output it does not start")
    check(e.cmd(cmd="open", rate=rate, buffer=256).get("ok"), "the device opens")
    check(speakers(0).get("ok"), "two speakers")
    bad_check = e.cmd(cmd="showwatch", on=True, check="[1,2]")
    check(bad_check.get("ok") is False, "a soundcheck that makes no sense is refused", bad_check)
    check(e.cmd(cmd="showwatch", on=True).get("ok"), "it listens")
    x, _ = wait(lambda x: x["state"] == "silent", 8)
    check(bool(x), "nothing plays: it says so")
    check(e.cmd(cmd="project", path=str(song(70))).get("ok") and e.cmd(cmd="play", beat=0).get("ok"), "a song plays")
    e.cmd(cmd="showwatch", action="check")
    x, seen = wait(lambda x: "check" in x, 22)
    check(bool(x) and len(x["check"]) == 22 and sum(c[1] for c in x["check"]) > 12 and x["share"] > 0.8, "the soundcheck is taken once it has heard enough", seen[-1:])
    first = x and x["check"]
    x, seen = wait(lambda x: x["compares"], 6)
    check(bool(x) and abs(x["level"]) < 1 and not x["warnings"], "the same again: nothing to say", seen[-1:])
    speakers(-9)
    x, seen = wait(lambda x: x["fresh"], 32)
    check(bool(x) and [w["id"] for w in x["fresh"]] == ["level"] and -11 < x["fresh"][0]["db"] < -4, "the speakers lose 9 dB: one warning, about the level", (x, seen[-1:]))
    check(e.cmd(cmd="showwatch", on=False).get("ok") and not e.cmd(cmd="status").get("inputOn"), "off: the input it opened is closed again")
    e.events = []
    check(e.cmd(cmd="showwatch", on=True, check=json.dumps(first)).get("ok"), "the next evening: with the soundcheck that was kept")
    x, seen = wait(lambda x: x["compares"], 14)
    check(bool(x) and -11 < x["level"] < -7, "it compares at once", seen[-1:])
    check(e.cmd(cmd="close").get("ok"), "the output closes")
    x, seen = wait(lambda x: x["state"] == "gone", 8)
    check(bool(x), "and it ends by itself", seen[-1:])
    e.cmd(cmd="quit"); e.p.wait(8)
    check(e.p.returncode == 0, "and it quits", e.p.returncode)
finally:
    if e.p.poll() is None:
        e.p.kill()
print(f"{bad} failed")
sys.exit(bad != 0)
