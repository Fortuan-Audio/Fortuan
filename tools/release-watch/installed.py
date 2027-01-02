#!/usr/bin/env python3
"""Does the download people really get start? A passed build does not say so (2 January 2027).

Downloads the Linux AppImage of the newest release, unpacks it and runs its own two self-tests under a virtual screen:
drawing off screen, and opening the window for 4 seconds. Mac and Windows are not covered here.

  python3 tools/release-watch/installed.py      exit 1 when it does not start"""
import json, os, subprocess, sys, tempfile, urllib.request

URL = 'https://github.com/Fortuan421/Fortuan/releases/latest/download/Fortuan-Linux.AppImage'


def read(path):
    with open(path) as f:
        return json.load(f)


def main():
    d = tempfile.mkdtemp(prefix='installed-')
    app = os.path.join(d, 'app.AppImage')
    urllib.request.urlretrieve(URL, app)
    os.chmod(app, 0o755)
    subprocess.run([app, '--appimage-extract'], cwd=d, check=True, capture_output=True, timeout=300)
    env = dict(os.environ, HOME=os.path.join(d, 'home'))
    os.makedirs(env['HOME'])
    for mode, result in (('--selftest', 'summary.json'), ('--selftest-window', 'window.json')):
        out = os.path.join(d, mode.lstrip('-'))
        os.makedirs(out)
        try:
            subprocess.run(['xvfb-run', '-a', '-s', '-screen 0 1600x1000x24', os.path.join(d, 'squashfs-root/usr/bin/fortuan'), mode, out],
                           env=env, check=True, capture_output=True, timeout=180)
            got = read(os.path.join(out, result))
            if 'error' in got or got.get('ok') is False or (mode == '--selftest-window' and not got.get('frames')):
                raise ValueError(f'it says {got}')
        except Exception as e:  # noqa: BLE001 - any way of not starting is the finding
            print(f'FAILED the released Linux app, {mode}: {e}')
            return 1
        print(f'ok   {mode}: {got}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
