"""Modulators beside a CLAP plug-in's values (PluginInstance::modulate): the knob and the saved settings stay where they are, and every
note has an envelope and a note LFO of its own.

    python3 tools/native-lab/clap_mod_check.py build/alengine <folder with Fortuan Test.clap> [outdir]

The test plug-in (native/testapp/claptest) writes down every value, modulation and note, and "wrong ..." for each rule of CLAP that the
host breaks (FORTUAN_TEST_MODS). Twice: the plug-in in the engine's own process, and apart in one of its own.
"""
import base64, json, math, os, struct, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
exe, folder = sys.argv[1], os.path.abspath(sys.argv[2])
out = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else tempfile.mkdtemp()); os.makedirs(out, exist_ok=True)
told = os.path.join(out, "mods.txt"); os.environ["FORTUAN_TEST_MODS"] = told
src = open(os.path.join(HERE, "nb_vst3_late_add_check.py")).read()
g = {}; exec(compile(src[src.index("import subprocess"):src.index("E = Engine()")], "helpers", "exec"), dict(globals()), g)
exec("import subprocess, threading"); globals().update(g); Engine.__init__.__globals__.update(globals())
SR, Q = 48000, 128

def lines():
    R = []
    for l in open(told):
        w = l.split()
        R.append({"k": "wrong", "what": " ".join(w[1:])} if w[0] == "wrong" else {"k": w[0], **{w[i]: float(w[i + 1]) for i in range(1, len(w) - 1, 2)}})
    return R
def fresh(): open(told, "w").close()

def run(apart):
    name = "apart: " if apart else "inside: "
    os.environ["AL_PLUG_APART"] = "1" if apart else "0"
    ok = lambda c, what, more=None: check(c, name + what, more)
    fresh(); E = Engine(); time.sleep(.2)
    found = {p["name"]: dict(p, path=b["path"]) for b in E.cmd(cmd="plugins", folders=folder, timeout=120).get("bundles", []) if b.get("ok") for p in b["plugins"]}
    if not {"Fortuan Test Tone", "Fortuan Test Gain"} <= set(found): return ok(False, "the test plug-ins are found", sorted(found))
    E.cmd(cmd="open", rate=SR, buffer=Q)
    spec = lambda n, k: {"path": found[n]["path"], "uid": found[n]["uid"], "name": n, "key": k}
    notes = [{"s": 1, "l": 1.5, "p": 60, "v": .8}, {"s": 1.5, "l": 1.5, "p": 64, "v": .8}]
    song = {"sr": SR, "quantum": Q, "bpm": 120, "master": 1, "masterFx": [], "inputs": {"@master": [{"from": "a"}]}, "frames": SR * 3,
            "nodes": [{"id": "a", "kind": "midi", "vol": .5, "pan": 0, "inst": {"preset": "vst3", "vst3": spec("Fortuan Test Tone", "i")},
                       "fx": [{"id": "x", "type": "vst3", "p": spec("Fortuan Test Gain", "f")}], "clips": [{"s": 0, "l": 8, "off": 0, "notes": notes}]}]}
    f = os.path.join(out, "song.json"); json.dump(song, open(f, "w")); r = E.cmd(cmd="project", path=f); ok(r.get("ok"), "the song loads", r)
    knob = lambda mods, b=.5, pts=(), **o: dict({"n": "a", "k": "inst", "key": "p7", "pts": list(pts), "map": [0, 1], "mods": mods}, **({"b": b} if b is not None else {}), **o)
    def play(L, secs=2.2):
        r = E.cmd(cmd="auto", list=json.dumps(L)); ok(r.get("ok") and not r.get("miss"), "the modulators are taken", r)
        time.sleep(.1); fresh(); E.cmd(cmd="play", beat=0); time.sleep(secs); E.cmd(cmd="stop"); time.sleep(.1); R = lines()
        bad = sorted({x["what"] for x in R if x["k"] == "wrong"}); ok(not bad, "no rule of CLAP is broken", bad); return R
    def level():
        st = E.cmd(cmd="plugstate", key="i", all=True)["states"]["i"]; b = base64.b64decode(st if isinstance(st, str) else st.get("st") or st.get("state")); return struct.unpack("<d", b[4:12])[0]
    env = {"t": "env", "a": 400, "dc": 100, "su": 1, "rl": 300, "d": .4}
    def ramps(R, what, mono=lambda t: 0, depth=24, slack=1.0):   # every note's own envelope
        ons = [r for r in R if r["k"] == "on"]; offs = {int(r["p"]): r["at"] for r in R if r["k"] == "off"}
        if not ok(len(ons) == 2 and ons[0]["id"] != ons[1]["id"] and min(o["id"] for o in ons) >= 0, what + ": two notes with a name each", ons) and len(ons) != 2: return
        for o in ons:
            M = [r for r in R if r["k"] == "mod" and r["id"] == o["id"]]; far = 0
            for m in M:
                t = (m["at"] - o["at"]) / SR; off = (m["at"] - offs[int(o["p"])]) / SR
                v = min(1, t / .4) if off < 0 else math.exp(-3 * off / .3); far = max(far, abs(m["v"] - depth * v - mono(m["at"])))
            ok(len(M) > 200 and M[0]["at"] == o["at"] and far < slack, "%s: note %d has its own envelope from its first frame (%d values, %.2f dB off at most)" % (what, o["p"], len(M), far))
            ok(any(r["k"] == "end" and r["id"] == o["id"] for r in R) and max(m["at"] for m in M) <= next(r["at"] for r in R if r["k"] == "end" and r["id"] == o["id"]) + 1024, "%s: nothing is said about note %d after its end" % (what, o["p"]))
    check_ = globals()["check"]
    def ok(c, what, more=None): check_(c, name + what, more); return bool(c)

    R = play([knob([env])]); ramps(R, "envelope")
    ok(not [r for r in R if r["k"] == "mod" and r["id"] < 0 and r["v"] != 0], "the whole plug-in is not moved by it")
    ok(all(abs(r["v"] + 30) < 1e-6 for r in R if r["k"] == "value") and abs(level() + 30) < 1e-6, "the knob and the saved settings stay at -30 dB", level())
    # one for all beside one for each: a note's amount has both in it
    R = play([knob([env, {"t": "steps", "n": 2, "st": [.5, .5], "per": 1, "d": .2}])]); ramps(R, "envelope and steps", mono=lambda t: 6)
    a = [r["v"] for r in R if r["k"] == "mod" and r["id"] < 0]; ok(not a or set(a) == {6.0}, "the steps alone go to the whole plug-in", a[:4])
    # a note LFO that begins high: from the first frame of the note
    R = play([knob([{"t": "lfo", "sh": 0, "rt": 1, "hz": 2, "ph": .25, "d": .3}])])
    for o in [r for r in R if r["k"] == "on"]:
        M = [r for r in R if r["k"] == "mod" and r["id"] == o["id"]]; off = next(r["at"] for r in R if r["k"] == "off" and r["p"] == o["p"])
        far = max([abs(m["v"] - 18 * math.cos(4 * math.pi * (m["at"] - o["at"]) / SR)) for m in M if m["at"] < off] or [99]); ok(M and M[0]["at"] == o["at"] and M[0]["v"] > 17.9 and far < 1, "note LFO: note %d begins at its top and goes its own way (%.2f dB off at most)" % (o["p"], far), M[:3])
    # a song LFO is one for all; never past the end of the knob
    R = play([knob([{"t": "lfo", "sh": 0, "per": 1, "d": 2}])]); A = [r for r in R if r["k"] == "mod" and r["id"] < 0]; V = [r["v"] for r in A]
    ok(len(V) > 100 and min(V) == -30 and max(V) == 30, "song LFO: for the whole plug-in, never past the ends of the knob", (len(V), min(V or [0]), max(V or [0])))
    same = {r["at"]: r["v"] for r in A}; N = [r for r in R if r["k"] == "mod" and r["id"] >= 0 and r["at"] in same]
    ok(all(abs(r["v"] - same[r["at"]]) < 1e-6 for r in N), "song LFO: a note that is told by its name hears the same (%d values)" % len(N))
    # a lane moves the value, the modulator stays beside it
    R = play([knob([{"t": "steps", "n": 2, "st": [1, 1], "per": 1, "d": .1}], b=None, pts=[0, .2, 0, 4, .8, 0])]); V = [r["v"] for r in R if r["k"] == "value"]
    ok(len(V) > 300 and V == sorted(V) and -48.2 < V[0] < -47.5 and {r["v"] for r in R if r["k"] == "mod"} <= {6.0, 0.0}, "lane: the value follows it alone", (V[:2], V[-2:]))
    # the hand on a modulated knob; then the modulator is taken away
    E.cmd(cmd="auto", list=json.dumps([knob([{"t": "steps", "n": 2, "st": [1, 1], "per": 1, "d": .1}])])); E.cmd(cmd="play", beat=0); time.sleep(.3); fresh()
    E.p.stdin.write(json.dumps({"cmd": "autobase", "n": "a", "k": "inst", "key": "p7", "b": .75}) + "\n"); E.p.stdin.flush(); time.sleep(.2); R = lines()
    ok([r["v"] for r in R if r["k"] == "value"] == [-15.0] and not [r for r in R if r["k"] == "mod" and r["id"] < 0], "the hand moves the value once, the modulation stays", R[:6])
    fresh(); E.cmd(cmd="auto", list="[]"); time.sleep(.3); R = lines(); E.cmd(cmd="stop")
    ok([r["v"] for r in R if r["k"] == "mod" and r["id"] < 0] == [0.0] and not [r for r in R if r["k"] == "value"] and abs(level() + 15) < 1e-6, "taken away: back to where the hand left it", (R[:6], level()))
    # an effect; and a parameter that takes no modulation is moved as before
    R = play([{"n": "a", "k": "fx", "d": "x", "i": 0, "key": "p7", "pts": [], "b": .5, "map": [0, 1], "mods": [{"t": "lfo", "per": 1, "d": .2}]},
              {"n": "a", "k": "inst", "key": "p9", "pts": [], "b": .5, "map": [0, 1], "mods": [{"t": "lfo", "sh": 0, "per": 1, "d": .5}]}], 1.2)
    V = [r["v"] for r in R if r["k"] == "mod"]; ok(len(V) > 200 and -12.001 <= min(V) < -11.9 and 11.9 < max(V) <= 12.001, "effect: moved beside its value", (len(V), V[:3]))
    ok(len({r["v"] for r in R if r["k"] == "value" and r["p"] == 9}) == 5, "a parameter without modulation is moved itself, as before")
    # an export
    E.cmd(cmd="auto", list=json.dumps([knob([env])])); time.sleep(.2); fresh(); r = E.cmd(cmd="bounce", scene=f, out=os.path.join(out, "x.wav"), rate=SR, auto=json.dumps([knob([env])]), **{"from": 0}, to=4, tail=1, timeout=60)
    R = lines(); ok(r.get("ok") and os.path.exists(os.path.join(out, "x.wav")), "the export is written", r); ramps(R, "export")
    ok(not [r for r in R if r["k"] == "wrong"], "export: no rule of CLAP is broken", [r for r in R if r["k"] == "wrong"][:3])
    E.cmd(cmd="quit"); time.sleep(.1)

run(False); run(True)
print("%d of %d checks passed" % (sum(results), len(results))); sys.exit(0 if all(results) else 1)
