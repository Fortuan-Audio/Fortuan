#!/usr/bin/env python3
"""Aliasing of every effect (alias_bench.cpp): which one folds distortion back into the sound, and by how much.

  python3 tools/native-lab/alias_bench.py BUILD [type ...] [--sq clean] [--inner 4x] [--from -80]

BUILD: a cmake build folder of native/ (the target alias_bench is built there). Every dial of the catalogue at its top on
its own, every choice on its own, and "hot": what drives the effect at its top, with every choice. Prints the worst lines."""
import json, os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HOT = re.compile(r"^(drive|heat|crunch|sat|satd|warm|push|dirt|grit|burn|d1|d2|d3|gain|cru|glue|tube|color|colour|amt|depth|age|tape|drv|dr|fdrive)$")


def build(nb):
    subprocess.check_call(["cmake", "--build", nb, "--target", "alias_bench"], stdout=subprocess.DEVNULL)
    return os.path.join(nb, "alias_bench")


def cases(only, extra):
    cat = json.load(open(os.path.join(ROOT, "native/app/devices/catalog.json"), encoding="utf-8"))
    for f in cat["fx"]:
        if f["group"] in ("MIDI", "Analysis") or f["type"] in ("vst3", "outbd", "conv", "cortex", "snps") or (only and f["type"] not in only): continue
        base = dict(extra)
        for p in f["p"]: base[p["k"]] = p["s"][2]
        for s in f.get("sel") or []:
            if s.get("def") is not None: base[s["k"]] = s["def"]
        if "mix" in base: base["mix"] = 100
        hot = dict(base); hot.update({p["k"]: p["s"][1] for p in f["p"] if HOT.match(p["k"])})
        yield f["type"], "default", base
        for p in f["p"]:
            if p["s"][1] != p["s"][2]: yield f["type"], p["k"] + " top", {**base, p["k"]: p["s"][1]}
        ways = [("", base)] + ([("hot ", hot)] if hot != base else [])
        if hot != base: yield f["type"], "hot", hot
        for name, w in ways:
            for s in f.get("sel") or []:
                for v in ([o[0] for o in s["o"]] if s["o"] else [True, False]): yield f["type"], "%s%s=%s" % (name, s["k"], v), {**w, s["k"]: v}


def measure(exe, rows):
    def part(k):
        with tempfile.NamedTemporaryFile("w", suffix=".json") as t:
            for ty, what, p in rows[k::4]: t.write(json.dumps({"type": ty, "what": what, "p": p}) + "\n")
            t.flush()
            r = subprocess.run([exe, t.name], capture_output=True, text=True)
            if r.returncode: print("stopped with", r.returncode, r.stdout.splitlines()[-1:], file=sys.stderr)
            return r.stdout.splitlines()
    with ThreadPoolExecutor(4) as ex: lines = [l for o in ex.map(part, range(4)) for l in o]
    return [(a, b, float(c), float(d), float(e), float(g)) for a, b, c, d, e, g in (l.split("|") for l in lines)]


if __name__ == "__main__":
    args = sys.argv[2:]; extra = {}; frm = -80.0
    if "--sq" in args: i = args.index("--sq"); extra["_sq"] = args[i + 1]; del args[i:i + 2]
    if "--inner" in args: i = args.index("--inner"); extra["irt"] = args[i + 1]; del args[i:i + 2]
    if "--from" in args: i = args.index("--from"); frm = float(args[i + 1]); del args[i:i + 2]
    res = measure(build(os.path.abspath(sys.argv[1])), list(cases(set(args), extra)))
    by = {}
    for r in res: by.setdefault(r[0], []).append(r)
    for ty, rs in sorted(by.items(), key=lambda kv: -max(r[2] if r[2] - r[3] > 6 else -200 for r in kv[1])):
        clear = sorted((r for r in rs if r[2] - r[3] > 6 and r[2] > frm), key=lambda r: -r[2])
        if clear or args: print("%-7s %s" % (ty, "  ".join("%s %.0f (calm %.0f)" % (r[1], r[2], r[3]) for r in clear[:6]) or "clean; loudest %.0f" % max(r[2] for r in rs)), " [%d ns a frame]" % (sum(r[5] for r in rs) / len(rs)))
