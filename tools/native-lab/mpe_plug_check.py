"""Every finger's own bend, pressure and slide in a plug-in (native/engine/plug/fingers.h), played live and from a clip.

    python3 tools/native-lab/mpe_plug_check.py build/alengine <folder with al-strict-synth.vst3 and al-clap-test.clap> [outdir]

The two test plug-ins write down what they hear (FORTUAN_TEST_FINGERS). Four ways: VST3 with note expression, VST3 on MIDI channels
(MPE switched on by hand), VST3 without MPE, CLAP. Needs an engine built with the plug-in kit, as nb_plugtime_check.py.
"""
import json, os, re, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
exe, folder = sys.argv[1], os.path.abspath(sys.argv[2])
out = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else tempfile.mkdtemp()); os.makedirs(out, exist_ok=True)
told = os.path.join(out, "fingers.txt"); os.environ["FORTUAN_TEST_FINGERS"] = told
src = open(os.path.join(HERE, "nb_vst3_late_add_check.py")).read()
g = {}; exec(compile(src[src.index("import subprocess"):src.index("E = Engine()")], "helpers", "exec"), dict(globals()), g)
exec("import subprocess, threading"); globals().update(g); Engine.__init__.__globals__.update(globals())

def lines():
    R = []
    for l in open(told):
        w = l.split(); R.append({"k": w[0], **{w[i]: float(w[i + 1]) for i in range(1, len(w) - 1, 2)}})
    return R
def fresh(): open(told, "w").close()
close_ = lambda a, b, e=.002: abs(a - b) < e

def way(name, plug, mpe, expr):
    os.environ.pop("FORTUAN_TEST_EXPRESSION", None)
    if expr: os.environ["FORTUAN_TEST_EXPRESSION"] = "1"
    fresh(); E = Engine(); time.sleep(.2)
    ok = lambda c, what, more="": check(c, name + ": " + what, more)
    found = {p["name"]: dict(p, path=b["path"]) for b in E.cmd(cmd="plugins", folders=folder, timeout=120).get("bundles", []) if b.get("ok") for p in b["plugins"]}
    p = next((v for k, v in found.items() if k == plug), None)
    if not p: check(False, name + ": the test plug-in is found", sorted(found)); return
    E.cmd(cmd="open", rate=48000, buffer=128)
    spec = {"path": p["path"], "uid": p["uid"], "name": plug, "key": "k"}
    if mpe: spec["mpe"] = mpe
    nex = lambda **k: {"nex": k}
    notes = [{"s": 1, "l": 2, "p": 60, "v": .8, **nex(ps=[[0, 0], [1, 12]], pp=[[0, .45], [1, 1]], pt=[[0, 0], [1, 1]])},
             {"s": 1, "l": 2, "p": 64, "v": .8, **nex(ps=[[0, -2], [1, -2]])}, {"s": 1, "l": 1, "p": 67, "v": .8}]
    def song(ns):
        s = {"sr": 48000, "quantum": 128, "bpm": 240, "master": 1, "masterFx": [], "inputs": {"@master": [{"from": "a"}]},
             "nodes": [{"id": "a", "kind": "midi", "vol": .5, "pan": 0, "inst": {"preset": "vst3", "vst3": spec}, "fx": [], "clips": [{"s": 0, "l": 8, "off": 0, "notes": ns}]}]}
        f = os.path.join(out, "song.json"); json.dump(s, open(f, "w")); return E.cmd(cmd="project", path=f)
    ok(song(notes).get("ok"), "the song loads")
    E.cmd(cmd="play", beat=0); time.sleep(1.3); E.cmd(cmd="stop"); time.sleep(.2)
    R = lines()
    ons = {int(r["p"]): r for r in R if r["k"] == "on"}; offs = [r for r in R if r["k"] == "off"]
    ok(sorted(ons) == [60, 64, 67] and len(offs) >= 3, "clip: three notes come and go", R[:12])
    if sorted(ons) != [60, 64, 67]: E.cmd(cmd="quit"); return
    clap = plug.startswith("Fortuan"); fine = expr or clap
    st = (lambda r: r["v"]) if clap else (lambda r: (r["v"] - .5) * 240)
    kinds = (2, 5) if clap else (2, 100001)   # tuning; slide (CLAP: brightness)
    def moves(id, t): return [r for r in R if r["k"] == "expr" and r["id"] == id and r["type"] == t]
    if fine:
        ok(ons[60]["id"] != ons[64]["id"] and ons[60]["ch"] != ons[64]["ch"] and ons[67]["ch"] == 0, "clip: the notes that move have a name and a channel each, the plain one stays on the first", ons)
        b = [st(r) for r in moves(ons[60]["id"], kinds[0])]
        ok(len(b) > 50 and b == sorted(b) and close_(b[0], 0, .02) and close_(b[-1], 12, .1), "clip: one note slides an octave up", b[:3] + b[-3:])
        c = [st(r) for r in moves(ons[64]["id"], kinds[0])]
        ok(len(c) and all(close_(x, -2, .01) for x in c), "clip: the other stays two semitones down", c[:4])
        s = [r["v"] for r in moves(ons[60]["id"], kinds[1])]
        ok(len(s) > 50 and close_(s[0], 0, .02) and s[-1] > .98, "clip: its place on the pad", s[:2] + s[-2:])
        q = [r["v"] for r in (moves(ons[60]["id"], 6) if clap else [r for r in R if r["k"] == "poly" and r["id"] == ons[60]["id"]])]
        ok(len(q) > 50 and close_(q[0], 0, .02) and q[-1] > .98, "clip: its pressure", q[:2] + q[-2:])
        i = R.index(ons[60]); ok(not any(r.get("id") == ons[60]["id"] for r in R[:i]), "clip: nothing is said about a note before it is there")
    elif mpe == "on":
        z = [(int(r["num"]), round(r["v"] * 127)) for r in R if r["k"] == "cc" and r["ch"] == 0 and r["num"] in (101, 100, 6)][:3]
        ok(z == [(101, 0), (100, 6), (6, 15)] and [r["at"] for r in R if r["k"] == "cc" and r["ch"] == 0 and r["num"] in (101, 100, 6)][:3] == [0, 1, 2], "it hears that 15 channels are fingers", z)
        ch = ons[60]["ch"]; b = [(r["v"] * 2 - 1) * 48 for r in R if r["k"] == "cc" and r["ch"] == ch and r["num"] == 129]
        ok(ch > 0 and ons[64]["ch"] > 0 and ch != ons[64]["ch"] and ons[67]["ch"] == 0, "clip: a channel each, the plain one on the first", ons)
        ok(len(b) > 50 and close_(b[0], 0, .02) and close_(b[-1], 12, .1), "clip: one note slides an octave up", b[:3] + b[-3:])
    else:
        ok(all(r["ch"] == 0 for r in ons.values()), "clip: all on the first channel", ons)
        b = [(r["v"] * 2 - 1) * 2 for r in R if r["k"] == "cc" and r["ch"] == 0 and r["num"] == 129]
        ok(len(b) > 10 and max(b) > 1.99 and max(b) <= 2.001, "clip: the first note's bend, as far as the wheel goes", b[:3] + b[-3:])
    # ---- live: ten fingers and more
    song([]); time.sleep(.2); fresh()
    def tell(**o): E.p.stdin.write(json.dumps(o) + "\n"); E.p.stdin.flush()   # (played notes are not answered)
    say = lambda t, c, p, v=0: tell(cmd="mpe", n="a", t=t, c=c, p=p, v=v)
    for i in range(1, 13): say("on", i, 40 + i, .7); say("bend", i, 40 + i, i / 10); say("press", i, 40 + i, .725); say("slide", i, 40 + i, 1)
    time.sleep(.15)
    for i in range(1, 13): say("off", i, 40 + i)
    time.sleep(.15); R = lines()
    ons = [r for r in R if r["k"] == "on"]; offs = [r for r in R if r["k"] == "off"]
    ok(len(ons) == 12 and len(offs) == 12, "live: twelve fingers down and up", (len(ons), len(offs)))
    if fine:
        ok(len({r["ch"] for r in ons}) == 12 and len({r["id"] for r in ons}) == 12 and all(any(close_(st(r), (o["p"] - 40) / 10, .01) for r in moves(o["id"], kinds[0])) for o in ons), "live: each has its own bend")
        ok(all(any(r["v"] > .99 for r in moves(o["id"], kinds[1])) for o in ons), "live: each has its own slide")
    elif mpe == "on":
        ok(len({r["ch"] for r in ons}) == 12 and all(any(r["k"] == "cc" and r["ch"] == o["ch"] and r["num"] == 129 and close_((r["v"] * 2 - 1) * 48, (o["p"] - 40) / 10, .01) for r in R) for o in ons), "live: each has its own bend")
        ok(all(any(r["k"] == "cc" and r["ch"] == o["ch"] and r["num"] == 128 and close_(r["v"], .5, .01) for r in R) for o in ons), "live: each has its own pressure")
    else: ok(all(r["ch"] == 0 for r in ons) and any(r["k"] == "cc" and r["num"] == 128 and close_(r["v"], .5, .01) for r in R), "live: one channel, the firmest pressure")
    fresh(); say("on", 3, 60, .8); time.sleep(.05); tell(cmd="live", n="a", t="panic"); say("on", 4, 62, .8); time.sleep(.05); say("off", 4, 62); time.sleep(.1); R = lines()
    ok(len([r for r in R if r["k"] == "on"]) == len([r for r in R if r["k"] == "off"]) == 2, "live: panic ends a finger", R)
    # a strike and the panic right behind it, in the same block of sound: nothing stays held
    fresh(); say("on", 5, 64, .8); tell(cmd="live", n="a", t="panic"); time.sleep(.1); R = lines()
    ok(len([r for r in R if r["k"] == "on"]) == len([r for r in R if r["k"] == "off"]), "live: a panic right after a strike leaves nothing held", R)
    E.cmd(cmd="quit"); time.sleep(.1)

way("VST3, note expression", "AL Strict Synth", None, True)
way("VST3, MPE by hand", "AL Strict Synth", "on", False)
way("VST3, no MPE", "AL Strict Synth", None, False)
way("CLAP", "Fortuan Test Tone", None, False)
print("%d of %d checks passed" % (sum(results), len(results))); sys.exit(0 if all(results) else 1)
