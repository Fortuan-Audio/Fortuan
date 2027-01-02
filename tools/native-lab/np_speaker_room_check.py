"""Measure speakers through the engine command path on the null device."""
import cmath
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import time

here = Path(__file__).resolve().parent
os.environ.update(AL_NULL_OUT_CH="4", AL_NULL_MIC_ALL="96", AL_NULL_MIC_DROP="3", AL_NULL_RECORD_ALL="1")
source = (here / "engine_project_test.py").read_text().split("results = []", 1)[0]
source = source.replace(
    'if "ev" in m: continue',
    'if "ev" in m: self.events = getattr(self, "events", []) + [m]; continue',
)
helpers = {"__file__": str(here / "engine_project_test.py")}
exec(compile(source, helpers["__file__"], "exec"), helpers)

e = helpers["Engine"]()
rate = 48000


def room(action="status", **args):
    return e.cmd(cmd="speakerroom", action=action, **args)


def result():
    deadline = time.monotonic() + 25
    while time.monotonic() < deadline:
        for event in getattr(e, "events", []):
            if event["ev"] == "speakerroom":
                e.events.remove(event)
                return event
        time.sleep(0.05)
    raise AssertionError("speaker calibration did not finish")


def check(ok, label, actual):
    if not ok:
        raise AssertionError(f"{label}: {actual}")
    print(f"ok {label}", flush=True)


def song(hz):
    folder = Path(helpers["out"])
    audio = folder / f"speaker-room-{hz}.wav"
    cycle = [0.25 * math.sin(2 * math.pi * hz * i / rate) for i in range(rate // hz)]
    data = struct.pack(f"<{len(cycle)}f", *cycle) * (4 * hz)
    header = struct.pack("<4sI4s4sIHHIIHH4sI", b"RIFF", 36 + len(data), b"WAVE",
                         b"fmt ", 16, 3, 1, rate, rate * 4, 4, 32, b"data", len(data))
    audio.write_bytes(header + data)
    scene = folder / f"speaker-room-{hz}.json"
    scene.write_text(json.dumps({
        "sr": rate, "quantum": 128, "bpm": 120, "frames": rate * 4,
        "nodes": [{"id": "tone", "kind": "audio", "in": str(audio), "vol": 1, "pan": 0}],
        "inputs": {"@master": [{"from": "tone"}]},
    }))
    return scene


def check_output():
    path = Path(helpers["REC"])
    with path.open("rb") as wav:
        header = wav.read(24)
    channels = int.from_bytes(header[22:24], "little")
    check(channels == 4, "four physical outputs recorded", channels)
    audio = helpers["wav_floats"](path)
    rows = [audio[c::channels] for c in range(channels)]
    groups = []
    window = rate // 100
    for start in range(0, len(rows[0]), window):
        active = {c for c, row in enumerate(rows)
                  if any(abs(x) > 1e-4 for x in row[start:start + window])}
        if active:
            if not groups or start - groups[-1][1] > rate // 2:
                groups.append([start, start, set()])
            groups[-1][1] = start
            groups[-1][2].update(active)
    played = [active for _, _, active in groups]
    # the song, both sweeps, then the woofer (its sweep is silent from 400 Hz to the last tick) and the tweeter (silent up to 3 kHz), the bass
    check(played == [{0}, {0}, {3}, {0}, {0}, {3}, {3}, {0, 3}], "each sweep uses only its target physical output, in order", played)
    last_window = groups[0][1]
    end = max(i for i in range(last_window, last_window + window) if abs(rows[0][i]) > 1e-4) + 1
    steady = max(abs(x) for x in rows[0][end - window:end - window + 48])
    tail = max(abs(x) for x in rows[0][end - 48:end])
    check(steady > 0.05 and tail < steady * 0.35, "the song fades at the device before calibration", (steady, tail))

    start = groups[-1][0] + rate // 2  # let the transfer finish fading in
    phase = [cmath.exp(-2j * math.pi * 100 * i / rate) for i in range(rate // 10)]
    source, destination = [sum(x * w for x, w in zip(row[start:start + len(phase)], phase))
                           for row in (rows[0], rows[3])]
    low = -0.5j / math.sqrt(2)  # half the Butterworth low-pass output at its crossover
    expected = low * 10**(-6 / 20) * cmath.exp(-2j * math.pi * 100 * 0.003) / (1 - low)
    ratio = destination / source if abs(source) > 1 else 0
    check(abs(ratio - expected) < 0.008, "the moved 100 Hz bass takes the destination's delay and gain", (ratio, expected))


try:
    opened = e.cmd(cmd="open", rate=rate, buffer=256)
    check(opened.get("ok"), "null device opens", opened)
    speakers = [{"id": "small", "ch": 0, "l": 1, "r": 0}, {"id": "large", "ch": 3, "l": 0, "r": 0}]
    setup = e.cmd(cmd="speakers", list=json.dumps(speakers))
    check(setup.get("ok"), "two separate outputs", setup)

    loaded = e.cmd(cmd="project", path=str(song(1000)))
    played = e.cmd(cmd="play", beat=0)
    check(loaded.get("ok") and played.get("ok"), "a song plays before measurement", (loaded, played))
    time.sleep(0.25)
    started = room("measure")
    check(started.get("ok"), "measure each physical output", started)
    blocked_export = e.cmd(cmd="bounce")
    check(blocked_export.get("error") == "speaker calibration is running", "export is blocked during measurement", blocked_export)
    blocked_record = e.cmd(cmd="record")
    check(blocked_record.get("error") == "speaker calibration is running", "recording is blocked during measurement", blocked_record)
    event = result()
    status = room()
    check(event.get("ok") and [x["ch"] for x in status.get("curves", [])] == [0, 3],
          "both coherent measurements are saved under their configured outputs", (event, status))
    check(status["changes"][-1]["timeMs"] > 0 and status["changes"][-1]["ids"] == ["small", "large"],
          "measurement logged with time and speakers", status)

    frozen = room("freeze", on=True)
    refused = room("measure")
    refused_clear = room("clear")
    refused_undo = room("undo")
    check(frozen.get("frozen") and all(r.get("ok") is False for r in (refused, refused_clear, refused_undo))
          and room()["curves"] == status["curves"], "frozen curves hold", (frozen, refused, refused_clear, refused_undo))
    unfrozen = room("freeze", on=False)
    started = room("measure", id="small")
    check(started.get("ok") and room("stop").get("ok"), "stop a measurement", started)
    cancelled = result()
    check(cancelled.get("ok") is False and room()["curves"] == status["curves"],
          "cancellation leaves the previous curves", cancelled)

    started = room("measure", id="small")
    reopened = e.cmd(cmd="input", on=True, uid="al-null-1")
    check(started.get("ok") and reopened.get("ok"), "reopen the mic during calibration", (started, reopened))
    interrupted = result()
    check(interrupted.get("ok") is False and room()["changes"] == unfrozen["changes"]
          and e.cmd(cmd="status").get("inputOn"), "an input restart cancels calibration and leaves the new stream open", interrupted)

    bass = room("bass", **{"from": "small", "to": "large", "hz": 95})
    check(bass.get("bass") == {"from": "small", "to": "large", "hz": 95},
          "explicit bass transfer", bass)
    dry = room("bass", hz=0)
    dry_again = room("bass", hz=0)
    undo = room("undo")
    check(dry.get("bass", {}).get("hz") == 0 and dry_again == dry and undo.get("bass") == bass["bass"],
          "repeated bass clear preserves the undo and change log", (dry, dry_again, undo))
    cleared = room("clear")
    cleared_again = room("clear")
    restored = room("undo")
    check(cleared.get("curves") == [] and cleared_again == cleared
          and restored.get("curves") == status["curves"] and restored.get("bass") == bass["bass"],
          "repeated clear preserves undo for the measured batch and bass route", (cleared, cleared_again, restored))

    bells = [[80, -3, 2], [300, -1.5, 4]]
    given = room("set", curves=json.dumps([{"id": "small", "bells": bells}]))
    check(given.get("ok") and [(c["ch"], c["bells"]) for c in given["curves"]] == [(0, bells)], "curves of an earlier measurement come back", given)
    wrong = [room("set", curves=json.dumps(c)) for c in ([{"id": "nobody", "bells": bells}], [{"id": "small", "bells": [[80, 3, 2]]}],
             [{"id": "small", "bells": [[80, -3, 2]] * 3}], [{"id": "small", "bells": [[80, -3]]}], {"id": "small"})]
    check(all(w.get("ok") is False for w in wrong) and room()["curves"] == given["curves"], "a lift, too much or nonsense is refused, and nothing changes", wrong)

    parts = [dict(speakers[0], hi=400), dict(speakers[1], lo=3000)]
    setup = e.cmd(cmd="speakers", list=json.dumps(parts))
    started = room("measure")
    event = result()
    cuts = {c["id"]: c["bells"] for c in room()["curves"]}
    check(setup.get("ok") and started.get("ok") and event.get("ok")
          and all(hz <= 400 for hz, _, _ in cuts["small"]) and all(hz >= 3000 for hz, _, _ in cuts["large"]),
          "a woofer and a tweeter are measured, each inside its own part", (setup, started, event, cuts))
    setup = e.cmd(cmd="speakers", list=json.dumps(speakers))

    cleared = room("clear")
    check(cleared.get("ok"), "room cuts cleared before the bass playback", cleared)
    speakers[1].update(ms=3, db=-6)
    setup = e.cmd(cmd="speakers", list=json.dumps(speakers))
    bass = room("bass", **{"from": "small", "to": "large", "hz": 100})
    loaded = e.cmd(cmd="project", path=str(song(100)))
    played = e.cmd(cmd="play", beat=0)
    check(all(r.get("ok") for r in (setup, bass, loaded, played)), "play 100 Hz through the bass route", (setup, bass, loaded, played))
    time.sleep(0.35)
    setup = e.cmd(cmd="speakers", list=json.dumps(speakers))
    check(setup.get("ok"), "republish the same outputs while bass is playing", setup)
    time.sleep(0.45)
    closed = e.cmd(cmd="close")
    check(closed.get("ok"), "output recording closes", closed)
    check_output()
finally:
    e.p.stdin.close()
    try:
        e.p.wait(timeout=10)
    except subprocess.TimeoutExpired:
        e.p.kill()
        e.p.wait()
