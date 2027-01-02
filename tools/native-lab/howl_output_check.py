"""Check Howl Guard on the main speaker pair using the null sound card.

    python3 tools/native-lab/howl_output_check.py build/alengine build/albus out/howl
"""
import json
import os
from pathlib import Path
import sys
import time


helpers_path = Path(__file__).with_name("engine_project_test.py")
helpers = {"__file__": str(helpers_path)}
exec(helpers_path.read_text().split("results = []", 1)[0], helpers)
out = Path(helpers["out"])
os.environ["AL_NULL_INPUT_TONE"] = "440"  # the mic gives a steady sine at 0.25


def command(engine, **args):
    reply = engine.cmd(**args)
    if not reply.get("ok"):
        raise RuntimeError(f"{args} failed: {reply}")
    return reply


def speaker_peak(case, *, rate=48000, guard=False, room=False, freeze=False, recording=False, fade_to_mute=False, cut=True):
    scene = out / f"monitor-{rate}.json"
    scene.write_text(json.dumps({
        "sr": rate, "quantum": 128, "bpm": 120, "master": 1, "frames": rate * 10,
        "nodes": [{"id": "mic", "kind": "audio", "vol": 1, "pan": 0, "fx": []}],
        "inputs": {"@master": [{"from": "mic"}]},
    }))
    rec = out / f"{case}.wav"
    helpers["REC"] = str(rec)
    engine = helpers["Engine"]()
    try:
        opened = command(engine, cmd="open", rate=rate, buffer=256)
        if opened["rate"] != rate:
            raise RuntimeError(f"{case}: expected {rate} Hz, got {opened['rate']} Hz")
        command(engine, cmd="project", path=str(scene))
        if room:
            command(engine, cmd="roomeq", sides=json.dumps([{"bells": [[440, 6, 2]]}]))
        if guard:
            command(engine, cmd="howlguard", action="start", output="al-null-1", pair=0, session=1, cut=cut)
        if freeze:
            command(engine, cmd="howlguard", action="freeze")
        if recording:
            command(engine, cmd="howlguard", action="recording", on=True)
        # A stable loud signal exceeds -6 dBFS without a feedback notch.
        command(engine, cmd="vxin", tracks=json.dumps([{"id": "mic", "ch": [0], "mode": "add", "gain": 4}]))
        deadline = time.monotonic() + 5
        while engine.cmd(cmd="status").get("peak", 0) < .65:
            if time.monotonic() >= deadline:
                raise RuntimeError(f"{case}: monitor mix never exceeded the ceiling")
            time.sleep(.025)
        if fade_to_mute:
            command(engine, cmd="outlevel", level=0, sec=1)
            deadline = time.monotonic() + 5
            while command(engine, cmd="outlevel", peek=True)["now"] > .8:
                if time.monotonic() >= deadline:
                    raise RuntimeError(f"{case}: output did not fade toward mute")
                time.sleep(.025)
    finally:
        command(engine, cmd="close")
        command(engine, cmd="quit")
        engine.p.wait(5)
    peak = max(map(abs, helpers["wav_floats"](str(rec))))
    limited = guard and cut and not recording
    correct = abs(peak - pow(10, -6 / 20)) <= .0001 if limited else peak >= .65
    print(f"{case}: speaker peak {peak:.6f}", flush=True)
    if not correct:
        raise RuntimeError(f"{case}: wrong peak at the speaker output")


speaker_peak("guard-off")
speaker_peak("watch-only", guard=True, cut=False)  # watching changes no sound
speaker_peak("room-off", guard=True)
speaker_peak("room-on", guard=True, room=True, freeze=True)
speaker_peak("recording", guard=True, recording=True)
speaker_peak("low-rate", rate=16000, guard=True)
speaker_peak("fade-to-mute", guard=True, fade_to_mute=True)
