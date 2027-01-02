#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fewer things, not more (docs/design/fewer-things.md): counts the commands and settings in the code against fewer.txt.

  check_fewer.py            says it when there are more; never fails a build (an update must not hang on it)
  check_fewer.py --write    puts today's numbers in fewer.txt
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
APP = ROOT / "native/app"
LIST = pathlib.Path(__file__).with_name("fewer.txt")
ID = r'"([a-z][A-Za-z0-9]*\.[A-Za-z0-9.]+)"'
COMMAND = [re.compile(r'(?<![\w.>])(?:C|cmd|add|addCmd)\(\s*' + ID + r'\s*,\s*"[^"]+"\s*,\s*"[^"]*"'), re.compile(r'\b\w+\.id\s*=\s*' + ID)]
SETTING = re.compile(r'(?<![\w.>])[TCSNX]\(' + ID + r'\s*,\s*"')


def count():
    commands, settings = set(), set()
    for p in sorted(APP.rglob("*.cpp")):
        if "tests" in p.parts:
            continue
        t = p.read_text(encoding="utf-8", errors="replace")
        if p.name.startswith("settings_schema") or p.name == "settings_more.cpp":
            settings |= set(SETTING.findall(t))
        else:
            for r in COMMAND:
                commands |= set(r.findall(t))
    return {"commands": len(commands), "settings": len(settings)}


def main():
    now = count()
    if "--write" in sys.argv:
        LIST.write_text("".join(f"{k} {v}\n" for k, v in now.items()))
        print("written:", now)
        return 0
    was = dict((a, int(b)) for a, b in (l.split()[:2] for l in LIST.read_text().splitlines() if l.strip() and l[0] != "#"))
    for k, v in now.items():
        if v > was[k]:
            print(f"::warning title=More {k}::{v - was[k]} more {k} than before ({v}, was {was[k]}). A new one replaces or joins an old one: docs/design/fewer-things.md")
        else:
            print(f"{k}: {v} (at most {was[k]})")
    return 0


sys.exit(main())
