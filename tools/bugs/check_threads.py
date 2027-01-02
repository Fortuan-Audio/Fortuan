#!/usr/bin/env python3
"""No new detached threads (docs/bugs/PREVENT.md, rule 7): nobody can stop or join one, so Quit and closing crash.
Fails when a file has more than tools/bugs/threads.json allows. --update rewrites that file (only to lower it, or
with a reason in the pull request)."""
import json, pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
ALLOWED = ROOT / "tools/bugs/threads.json"
# a lambda thread's "}).detach()", or .detach() on something named as a thread; SkPathBuilder::detach is not meant
PATTERN = re.compile(r"\}\s*\)\s*\.detach\(\)|std::thread\b[^;{]*\.detach\(\)|\b\w*(?:thread|worker)\w*\.detach\(\)", re.I)

def count():
    found = {}
    for f in sorted((ROOT / "native").rglob("*")):
        rel = f.relative_to(ROOT)
        if f.suffix not in (".cpp", ".h", ".inc", ".mm") or {"third_party", "tests"} & set(rel.parts):
            continue
        n = len(PATTERN.findall(f.read_text(errors="ignore")))
        if n:
            found[rel.as_posix()] = n
    return found

found = count()
if "--update" in sys.argv:
    ALLOWED.write_text(json.dumps(found, indent=1) + "\n")
    sys.exit(0)
allowed = json.loads(ALLOWED.read_text())
more = [f"{f}: {n} detached threads, {allowed.get(f, 0)} allowed" for f, n in found.items() if n > allowed.get(f, 0)]
if more:
    print("\n".join(more))
    print("Keep the thread and join it (docs/bugs/PREVENT.md, rule 7).")
    sys.exit(1)
print(f"detached threads: {sum(found.values())}, none new")
