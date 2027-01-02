#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
# SPDX-License-Identifier: GPL-3.0-or-later
"""The engine guide (native/README.md) is short and true (Ilja, Roast Room round five, 31 Dec 2026).

  check_guide.py            every path it names is there, every call and program it names is in the code, one page long
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
GUIDE = ROOT / "native/README.md"
MOST = 90  # lines: one page
bad = []


def read(p):
    return (ROOT / p).read_text(encoding="utf-8", errors="replace")


def main():
    text = GUIDE.read_text(encoding="utf-8")
    lines = text.count("\n")
    if lines > MOST:
        bad.append(f"{lines} lines: a page has at most {MOST}")
    named = set(re.findall(r"`([^`\n]+)`", text))
    paths = {n for n in named if re.match(r"(native|tools|docs|\.github)/[\w./-]+$", n)}
    paths |= set(re.findall(r"^    ((?:tools|native)/[\w./-]+)", text, re.M))
    for p in sorted(paths):
        if not (ROOT / p).exists():
            bad.append(f"{p} is not there")
    if len(paths) < 15:
        bad.append(f"only {len(paths)} paths found: this check no longer reads the page")
    engine = "".join(read(p.relative_to(ROOT)) for p in sorted((ROOT / "native/engine/thalamus").rglob("*")) if p.is_file())
    if "swapMoment" in named and "static void swapMoment(" not in engine:
        bad.append("swapMoment is not in the engine")
    cmake = read("native/CMakeLists.txt")
    for t in ("alengine", "albus"):
        if not re.search(rf"add_executable\({t}\b", cmake):
            bad.append(f"no program {t} in native/CMakeLists.txt")
    # what it says about plain calls: each kind has its call, and the app sends none of them as text
    head = read("native/engine/thalamus/thalamus.h")
    for call in ("play", "live", "setParam", "launch", "click", "countIn", "listen", "testTone", "outLevel", "difference", "liveTracks"):
        if not re.search(rf"\b{call}\w*\(", head):
            bad.append(f"thalamus.h has no call {call}")
    app = [p for p in (ROOT / "native/app").rglob("*") if p.suffix in (".cpp", ".h", ".mm") and "tests" not in p.parts]
    text_line = re.compile(r'\\"cmd\\":\\"(play|stop|live|param|clips|click|cin|listen|tone|difference|outlevel)\\"')
    for p in app:
        for n, l in enumerate(p.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            if (m := text_line.search(l)) and not l.lstrip().startswith("//"):
                bad.append(f"{p.relative_to(ROOT)}:{n} sends \"{m[1]}\" as text: use its call in thalamus.h")
    for b in bad:
        print("engine guide:", b)
    print("engine guide:", f"{len(bad)} wrong" if bad else f"true ({lines} lines, {len(paths)} paths)")
    return 1 if bad else 0


sys.exit(main())
