#!/usr/bin/env python3
# The sound thread never waits. Runs the engine's own checks on a build with clang's RealtimeSanitizer (cmake -S native -B
# build-rt -G Ninja -DCMAKE_CXX_COMPILER=clang++-20 -DAL_RTSAN=ON) and lists every place where the sound thread took or gave
# back memory, waited for a lock, opened a file or slept while it had sound to deliver (native/common/rt_check.h).
#   python3 tools/native-lab/rt_check.py build-rt/alengine build-rt/albus out [--only nb_live] [--jobs 3] [--slow 3]
# With rt_devices beside the engine (native/tests/rt_devices.cpp) it also plays every effect and instrument, every preset, dial and menu.
# Fails when there is one. Whether the checks themselves pass is not judged here: this build is slow, and they run elsewhere.
import argparse, collections, concurrent.futures, glob, os, re, shutil, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
CHECKS = ["engine_project_test", "nb_record_check", "nb_live_check", "nb_edit_check", "nb_twobuf_check", "nb_midi_check", "nb_params_check", "nb_seam_check",
          "nb_switch_check", "nb_tap_check", "nb_cores_check", "nb_parts_check", "nb_setlist_check", "nb_stop_hush_check", "np_cards_check",
          "nb_record_lost_check", "nb_early_check", "nb_difference_check", "nb_played_check", "nb_mixed_check", "nb_joined_check", "nb_loopseam_check", "nb_lowbuffer_check",
          "nb_autofreeze_check", "nb_mod_check", "np_room_check", "howl_output_check", "np_speaker_tracks_check", "stage_test_sound_check", "card_change_check"]
# Giving a lock back after try_lock does not wait. A lock that is waited for is reported at the lock itself.
SUPPRESS = "call-stack-contains:pthread_mutex_unlock\nfunction-name-matches:pthread_mutex_unlock\n"

def run(name, a, sup):
    out = os.path.abspath(os.path.join(a.out, name)); shutil.rmtree(out, ignore_errors=True); os.makedirs(out)
    env = dict(os.environ, AL_TEST_SLOW=str(a.slow), RTSAN_OPTIONS=f"halt_on_error=false:suppressions={sup}")
    sym = shutil.which("llvm-symbolizer-20") or shutil.which("llvm-symbolizer")
    if sym: env["RTSAN_SYMBOLIZER_PATH"] = sym
    exe = {}
    for k, real in (("engine", a.engine), ("albus", a.albus)):   # the reports go to stderr, which most checks throw away: kept here
        exe[k] = f"{out}/{k}.sh"; open(exe[k], "w").write(f'#!/bin/sh\nexec "{os.path.abspath(real)}" "$@" 2>>"{out}/rt.$$"\n'); os.chmod(exe[k], 0o755)
    with open(out + "/check.txt", "w") as f:
        try: code = subprocess.run([sys.executable, f"{HERE}/{name}.py", exe["engine"], exe["albus"], out + "/o"], stdout=f, stderr=f, env=env, timeout=a.limit).returncode
        except subprocess.TimeoutExpired: code = "stopped after the time limit"
    text = "".join(open(p, errors="replace").read() for p in sorted(glob.glob(out + "/rt.*")))
    return name, code, text

def devices(a, sup):
    exe = os.path.join(os.path.dirname(os.path.abspath(a.engine)), "rt_devices"); app = f"{HERE}/../../native/app/devices/"
    if not os.path.exists(exe): return print("     rt_devices is not built: the devices are not played")
    env = dict(os.environ, RTSAN_OPTIONS=f"halt_on_error=false:suppressions={sup}"); sym = shutil.which("llvm-symbolizer-20") or shutil.which("llvm-symbolizer")
    if sym: env["RTSAN_SYMBOLIZER_PATH"] = sym
    for how in ("every sound", "check"):
        r = subprocess.run([exe, app + "catalog.json", app + "inst_presets.json"] + (["-", "check"] if how == "check" else []), capture_output=True, text=True, errors="replace", env=env, timeout=1200)
        print("\n".join(l for l in r.stdout.splitlines() if "no sound of its own" not in l))
        yield "devices, " + how, r.returncode, r.stderr if how == "every sound" else ""   # the check compares sounds as an export makes them: that may take memory

def places(text):
    for part in text.split("ERROR: RealtimeSanitizer")[1:]:
        what = re.search(r"function `([^`]+)`", part)
        frames = re.findall(r"#\d+ 0x[0-9a-f]+ in (.+?) (/\S+?):(\d+)", part.split("SUMMARY")[0])
        own = [(f, os.path.relpath(p, os.path.dirname(os.path.dirname(HERE))), n) for f, p, n in frames if "/native/" in p and "/third_party/" not in p]
        yield what.group(1) if what else "?", tuple(f"{p}:{n}" for f, p, n in own[:4])

def main():
    p = argparse.ArgumentParser(); p.add_argument("engine"); p.add_argument("albus"); p.add_argument("out")
    p.add_argument("--only", default=""); p.add_argument("--jobs", type=int, default=3); p.add_argument("--slow", type=int, default=3); p.add_argument("--limit", type=int, default=300)
    a = p.parse_args(); os.makedirs(a.out, exist_ok=True)
    if b"__rtsan_realtime_enter" not in open(a.engine, "rb").read(): sys.exit("this engine is not built with -DAL_RTSAN=ON")
    sup = os.path.abspath(a.out + "/calm.txt"); open(sup, "w").write(SUPPRESS)
    found = collections.defaultdict(set); ran = 0
    for name, code, text in (devices(a, sup) or ()) if a.only in "devices" else ():
        ran += 1; here = set(places(text))
        for k in here: found[k].add(name)
        if code: found[(f"{name} ended with {code}", ())].add(name)
        print(f"{'FAIL' if here or code else 'ok  '} {name}: {len(here)} places", flush=True)
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        for name, code, text in ex.map(lambda n: run(n, a, sup), [c for c in CHECKS if a.only in c]):
            ran += 1; here = set(places(text))
            for k in here: found[k].add(name)
            print(f"{'ok  ' if not here else 'FAIL'} {name}: {len(here)} places" + ("" if code == 0 else f"   (the check itself ended with {code})"), flush=True)
    for (what, at), who in sorted(found.items(), key=lambda x: x[0][1]): print(f"\n  {what}   [{', '.join(sorted(who))}]\n    " + "\n    ".join(at))
    print(f"\nrt_check: {ran} checks, {len(found)} failed")
    sys.exit(1 if found or not ran else 0)
main()
