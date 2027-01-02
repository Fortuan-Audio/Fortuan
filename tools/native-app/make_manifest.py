#!/usr/bin/env python3
"""Task IAU: the list the installed app reads to find a new version (native/app/frame/updater.h).

  make_manifest.py --version 1.803 --build 290 --base https://github.com/<repo>/releases/download/<tag> \
      --mac Fortuan-Native-mac-universal.zip --win Fortuan-Native-windows-x64.zip [--linux Fortuan-Native-linux-x64.AppImage] --notes update-notes.txt --out fortuan-native-manifest.json

With only one of --mac, --win or --linux it writes that system's own list (publish_system.py); with --mac and --win, the combined one.

Size and SHA-256 are those of the files given here. The Mac zip is universal, so Apple Silicon (top level) and Intel
(block macx64) name the same file. Block `linux` is the AppImage; without it Linux copies hear of nothing. An app only offers what is newer than itself, and refuses a file that differs."""
import argparse, hashlib, json, os, re, sys

from check_notes import plain


def entry(path, base):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    size = os.path.getsize(path)
    if not size:
        sys.exit(f'{path} is empty')
    return {'url': f'{base.rstrip("/")}/{os.path.basename(path)}', 'size': size, 'sha256': h.hexdigest()}


def main():
    a = argparse.ArgumentParser()
    for k in ('version', 'build', 'base', 'notes', 'out'):
        a.add_argument('--' + k, required=True)
    a.add_argument('--linux')
    a.add_argument('--mac')
    a.add_argument('--win')
    a = a.parse_args()
    if not a.mac and not a.win and not a.linux:
        sys.exit('give --mac, --win or --linux')
    if not re.fullmatch(r'\d+(\.\d+)+', a.version):
        sys.exit(f'not a version: {a.version!r}')
    if not a.base.startswith(('https://github.com/', 'https://gitlab.com/api/v4/projects/90964595/packages/generic/')):
        sys.exit('the app only takes downloads from our GitHub and GitLab')
    with open(a.notes, encoding='utf-8') as f:
        notes = [l.strip() for l in f if re.match(r'v\d+(\.\d+)+ ', l)][:40]  # newest first; the app shows those newer than itself
    m = {'version': a.version, 'build': int(a.build), 'notes': '\n'.join(map(plain, notes)), 'changes': '\n'.join(notes)}
    if a.mac:
        m.update(entry(a.mac, a.base))
        m['macx64'] = entry(a.mac, a.base)
    if a.win:
        m['win'] = entry(a.win, a.base)
    if a.linux:
        m['linux'] = entry(a.linux, a.base)
    with open(a.out, 'w', encoding='utf-8') as f:
        json.dump(m, f, ensure_ascii=False, indent=1)
    print(json.dumps({k: v for k, v in m.items() if k not in ('notes', 'changes')}, indent=1))


main()
