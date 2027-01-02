#!/usr/bin/env python3
"""The names of the functions in a build of Fortuan, for reading crash reports (docs/native-ui/crash-reports.md).

    make_symbols.py --plat mac-arm64|mac-x64|win-x64|linux-x64 --bin <program or, on Windows, its .map file> \
                    --version 1.869 --build 1234 --out <folder>

Writes symbols-<version>-<build>-<plat>.txt.gz: lines "<offset from the start of the program, hex> <name>", sorted."""
import argparse
import gzip
import os
import re
import shutil
import subprocess
import sys


def run(*cmd, **kw):
    return subprocess.run(cmd, check=True, stdout=subprocess.PIPE, text=True, errors="replace", **kw).stdout


def from_nm(text, base):
    for line in text.splitlines():
        m = re.match(r"([0-9a-f]+) [tTwW] (.+)", line)
        if m and int(m[1], 16) >= base:
            yield int(m[1], 16) - base, m[2]


def mac(path, plat):
    arch = "arm64" if plat.endswith("arm64") else "x86_64"
    # off a Mac, LLVM's nm reads the released program too: names for a build that published none
    nm = ["xcrun", "nm", "-arch", arch] if shutil.which("xcrun") else ["llvm-nm", "--arch=" + arch]
    return from_nm(run(*nm, "-n", "-C", path), 0x100000000)

def linux(path):
    first = re.search(r"^\s*LOAD\s+0x[0-9a-f]+\s+0x([0-9a-f]+)", run("readelf", "-lW", path), re.M)
    return from_nm(run("nm", "-n", "-C", path), int(first[1], 16))


def windows(path):
    text = open(path, encoding="utf-8", errors="replace").read()
    base = int(re.search(r"Preferred load address is ([0-9a-fA-F]+)", text)[1], 16)
    # lld-link writes no "f" beside a function (Microsoft's linker does), so a function is whatever lies in a section of code
    code = set(re.findall(r"^ ([0-9a-f]{4}):[0-9a-f]{8} [0-9a-f]+H \S+\s+CODE\s*$", text, re.M))
    found = [(int(m[3], 16) - base, m[2]) for m in re.finditer(r"^ ([0-9a-f]{4}):[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16}) ", text, re.M) if m[1] in code]
    tool = shutil.which("llvm-undname") or next((p for p in (r"C:\Program Files\LLVM\bin\llvm-undname.exe",) if os.path.exists(p)), None)
    if not tool:
        print("::warning title=Symbols::no llvm-undname, the names stay as the linker writes them")
        return found
    plain = {}  # it answers each name with itself, then the readable one, then an empty line
    # not run(): one name it cannot read makes it end with 1, and all the others are still answered
    out = subprocess.run([tool, "--no-calling-convention", "--no-return-type", "--no-access-specifier", "--no-member-type"], stdout=subprocess.PIPE,
                         stderr=subprocess.DEVNULL, text=True, errors="replace", input="\n".join(n for _, n in found if n.startswith("?")) + "\n").stdout
    for block in re.split(r"\n\s*\n", out):
        lines = block.strip().splitlines()
        if len(lines) >= 2 and not lines[1].startswith("error"):
            plain[lines[0].strip()] = lines[1].strip()
    return [(at, plain.get(n, n)) for at, n in found]


def main():
    ap = argparse.ArgumentParser()
    for a in ("plat", "bin", "version", "build", "out"):
        ap.add_argument("--" + a, required=True)
    a = ap.parse_args()
    found = windows(a.bin) if a.plat.startswith("win") else linux(a.bin) if a.plat.startswith("linux") else mac(a.bin, a.plat)
    names = {}
    for at, name in found:
        name = name if len(name) <= 300 else name[:300] + "..."  # some templates fill a page
        if at not in names or len(name) < len(names[at]):
            names[at] = name
    if len(names) < 1000 or not any("fn::" in n for n in names.values()):
        sys.exit(f"only {len(names)} names in {a.bin}: that is not the program, or it was stripped")
    os.makedirs(a.out, exist_ok=True)
    to = os.path.join(a.out, f"symbols-{a.version}-{a.build}-{a.plat}.txt.gz")
    with open(to, "wb") as f, gzip.GzipFile("", "wb", mtime=0, fileobj=f) as z:
        for at in sorted(names):
            z.write(f"{at:x} {names[at]}\n".encode())
    print(f"{to}: {len(names)} names, {os.path.getsize(to)} bytes")


main()
