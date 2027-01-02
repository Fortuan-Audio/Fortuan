#!/usr/bin/env python3
"""Writes status.json for the public Builds map. Public APIs only, no keys. Run every minute (cron).
Usage: collect.py OUTDIR   (OUTDIR/extra/*.json: optional jobs other machines report, same shape as a job)"""
import glob, json, os, statistics, sys, time, urllib.request
OUT = sys.argv[1]
GL = "https://gitlab.com/api/v4/projects/90964595"
GH = "https://api.github.com/repos/Fortuan421/Fortuan"
CACHE = os.path.join(OUT, ".cache.json")
try:
    with open(CACHE) as f:
        cache = json.load(f)
except Exception:
    cache = {}
errors = []
RETRY_SECONDS = 60

def get(url, every, headers=None):
    """Cache successful responses and serve the last good response during a failure."""
    c = cache.get(url)
    host = url.split("/")[2]
    if c:
        # Finishing a pipeline must not extend the lifetime of a jobs response fetched while it was live.
        lifetime = min(every, c.get("every", 0))
        failed = c.get("failed", False)
        if failed:
            lifetime = min(lifetime, RETRY_SECONDS)
        if time.time() - c["t"] < lifetime:
            if failed:
                errors.append(host)
            return c["v"]
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "builds-map", **(headers or {})})
        with urllib.request.urlopen(req, timeout=20) as response:
            v = json.load(response)
        cache[url] = {"t": time.time(), "v": v, "every": every}
        return v
    except Exception:
        errors.append(host)
        if c:
            c.update(t=time.time(), every=min(every, c.get("every", 60)), failed=True)
            return c["v"]
        return None

def system_of(name):
    n = name.lower()
    return "Windows" if "win" in n or "msix" in n else "Mac" if "mac" in n else "Linux"

jobs, done = [], {}
for p in (get(GL + "/pipelines?per_page=15", 60) or []):
    live = p["status"] in ("running", "pending", "created")
    for j in (get("%s/pipelines/%s/jobs" % (GL, p["id"]), 55 if live else 86400) or []):
        if j["status"] == "success" and j.get("duration"): done.setdefault(j["name"], []).append(j["duration"])
        jobs.append({"by": "GitLab", "name": j["name"], "system": system_of(j["name"]), "state": j["status"],
                     "started": j.get("started_at"), "ended": j.get("finished_at"), "seconds": j.get("duration")})
for j in jobs:
    if j["state"] == "running" and done.get(j["name"]) and j["seconds"]:
        usual = statistics.median(done[j["name"]])
        j["percent"] = min(95, int(100 * j["seconds"] / usual)); j["usual"] = usual
for f in glob.glob(os.path.join(OUT, "extra", "*.json")):
    try:
        if time.time() - os.path.getmtime(f) < 6 * 3600: jobs.append(json.load(open(f)))
    except Exception: pass
order = {"running": 0, "pending": 1, "created": 2}
jobs.sort(key=lambda j: j.get("started") or "", reverse=True)
jobs.sort(key=lambda j: order.get(j["state"], 3))

nodes = {}
def node(i, state, note): nodes[i] = {"state": state, "note": note}

# GitHub: 'locked' when the newest failed run never started a step
github = "wait"
runs = (get(GH + "/actions/runs?per_page=10", 180) or {}).get("workflow_runs", [])
ended = [r for r in runs if r["status"] == "completed" and r["conclusion"] in ("success", "failure")]
if ended:
    r = ended[0]
    if r["conclusion"] == "success": github = "ok"
    else:
        js = (get(r["jobs_url"], 86400) or {}).get("jobs", [])
        failed = [j for j in js if j["conclusion"] == "failure"]
        github = "locked" if failed and not any(j.get("steps") for j in failed) else "ok"
    node("github", github, {"ok": "Builds start.", "locked": "Builds do not start."}.get(github, ""))

releases = []
for r in (get(GH + "/releases?per_page=10", 300) or []):
    if not r["draft"] and not r["prerelease"] and r["tag_name"].startswith("fortuan-"):
        releases.append({"version": r["tag_name"].split("-")[1], "at": r["published_at"]})
if releases: node("releases", "ok", "Newest: %s." % releases[0]["version"])

snap = get("https://api.snapcraft.io/v2/snaps/info/fortuan?fields=version,revision", 600, {"Snap-Device-Series": "16"})
snap_v = next((c["version"] for c in (snap or {}).get("channel-map", []) if c["channel"]["name"] == "stable"), None)
if snap_v:
    same = releases and snap_v == releases[0]["version"]
    node("snap", "ok" if same else "wait", "Has %s." % snap_v)

for sysname, i in (("Linux", "gitlab-free"), ("Mac", "gitlab-oss"), ("Windows", "gitlab-win")):
    mine = [j for j in jobs if j["by"] == "GitLab" and j["system"] == sysname]
    last = next((j for j in mine if j["state"] in ("success", "failed")), None)
    now = any(j["state"] == "running" for j in mine)
    if mine:
        node(i, "ok" if last and last["state"] == "success" else "wait",
             ("Building now. " if now else "") + ("Last run passed." if last and last["state"] == "success" else
              "Last run failed." if last else "No finished run yet."))

os.makedirs(OUT, exist_ok=True)
def save(path, data):
    with open(path + ".new", "w") as f:
        json.dump(data, f)
    os.replace(path + ".new", path)
save(os.path.join(OUT, "status.json"), {"at": int(time.time()), "nodes": nodes, "jobs": jobs[:12],
                                        "releases": releases[:5], "unreachable": sorted(set(errors))})
save(CACHE, cache)
