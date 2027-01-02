"""The spare computer's check (native/tests/twin_check.cpp): a leader and a follower on this computer, over its own network.

    python3 tools/native-lab/twin_check.py build/altwincheck outdir [seconds]

Passes when the follower (1) makes the leader's samples at the same places of the song, (2) is silent while the leader lives and after
it is switched off on purpose, (3) is heard soon after the leader dies or freezes, (4) stays silent while a very long song comes across.
"""
import array, json, math, os, signal, struct, subprocess, sys, time
exe, out = sys.argv[1], sys.argv[2]; secs = float(sys.argv[3]) if len(sys.argv) > 3 else 20
VOICES = int(os.environ.get("TWIN_TRACKS", "12"))   # both programs render in real time on this one computer
here = os.path.dirname(os.path.abspath(__file__)); os.makedirs(out, exist_ok=True)
subprocess.run([sys.executable, os.path.join(here, "seal_songs.py"), out], check=True)
song = json.load(open(out + "/instruments-1.json")); fx = json.load(open(out + "/effects-2.json"))
audio = [n for n in fx["nodes"] if n["kind"] == "audio"]
song["nodes"] = song["nodes"][:VOICES]
for i, n in enumerate(song["nodes"]): n["fx"] = [dict(audio[i % len(audio)]["fx"][0], id="fx%d" % i)]
song["inputs"]["@master"] = [{"from": n["id"]} for n in song["nodes"]]
song["nodes"].append({"id": "file", "kind": "audio", "vol": .4, "pan": 0, "fx": [], "aclips": [{"file": "src.wav", "at": 0, "off": 0, "dur": 6, "gain": 1}]})
song["inputs"]["@master"].append({"from": "file"})
json.dump(song, open(out + "/twin.json", "w"))
REC = struct.Struct("<qqIIf256f4x")
def read(path):
    d = open(path, "rb").read()
    return [(r[0], r[1], r[2], r[3], r[4], r[5:]) for r in (REC.unpack_from(d, i) for i in range(0, len(d) - REC.size + 1, REC.size))]
bad = 0
def check(ok, what, more=""):
    global bad
    bad += not ok; print("ok  " if ok else "FAIL", what, more, flush=True)
def db(x): return 10 * math.log10(x) if x > 0 else -999
big = json.loads(json.dumps(song))   # the same with a silent track of very many notes: writing it out as text takes longer than the silence that means "gone"
big["nodes"].append({"id": "many", "kind": "inst", "inst": song["nodes"][0]["inst"], "vol": 0, "pan": 0, "fx": [],
                     "clips": [{"s": 1000, "l": 100000, "notes": [{"p": 36 + i % 60, "s": i / 7, "l": 0.1 + i % 3 / 3, "v": 0.5 + i % 7 / 21} for i in range(int(os.environ.get("TWIN_NOTES", "400000")))]}]})
big["inputs"]["@master"].append({"from": "many"})
json.dump(big, open(out + "/twin.json.big", "w"))
for end in sys.argv[4:] or ["stop", "die", "freeze", "edit"]:
    a, b = out + "/lead-%s.bin" % end, out + "/follow-%s.bin" % end
    follow = subprocess.Popen([exe, "follow", "-", b, str(secs + 7), "-"], stdout=subprocess.PIPE, text=True)
    time.sleep(0.5)
    lead = subprocess.Popen([exe, "lead", out + "/twin.json", a, str(secs), end], stdout=subprocess.PIPE, text=True)
    said = follow.communicate(timeout=secs + 60)[0].strip()
    if end == "freeze": lead.send_signal(signal.SIGKILL)
    lead_said = lead.communicate(timeout=30)[0].strip()
    print("--", end, "|", lead_said, "|", said)
    A, B = read(a), read(b)
    played = {}   # the leader's sound by its place in the song, sample by sample
    for r in A:
        if r[0] > 0:
            for i in range(128): played[r[0] - 128 + i] = (r[5][2 * i], r[5][2 * i + 1])
    same = total = 0; err = sig = 0.0
    for r in B:
        if r[0] > 0 and not r[3] and all(r[0] - 128 + i in played for i in range(128)):
            p = tuple(v for i in range(128) for v in played[r[0] - 128 + i]); total += 1
            if p == r[5]: same += 1
            err += sum((x - y) ** 2 for x, y in zip(p, r[5])); sig += sum(x * x for x in p)
    slips = int(said.split("slips=")[1].split()[0])
    if end != "edit": check(total > secs * 375 * 0.8, "%s: the follower plays along" % end, "(%d blocks compared)" % total)
    if end != "edit": check(total > 0 and total - same <= 3 * slips, "%s: same sound at the same place" % end, "(%d of %d blocks bit for bit, %d nudged to keep time, difference over all %.1f dB)" % (same, total, slips, db(err / sig) if sig and err else -999))
    last = A[-1][1]
    loud_before = [r for r in B if r[1] < last and r[4] > 0]
    check(not loud_before, "%s: silent while the leader lives" % end, "(%d loud blocks)" % len(loud_before))
    heard = [r for r in B if r[4] > 1e-4]
    if end == "edit":
        check(not heard and "took=0" in said, "edit: a very long song is no sign that the leader is gone")
    elif end == "stop":
        check(not heard and "took=0" in said, "stop: switched off on purpose, stays silent")
    else:
        check(bool(heard), "%s: takes over" % end, "(heard %.0f ms after the leader's last block)" % ((heard[0][1] - last) / 1e6) if heard else "")
sys.exit(1 if bad else 0)
