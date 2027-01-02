#!/usr/bin/env python3
"""Can people already get this version, or a newer one, on this system?  is_out.py mac|win|linux 1.873   -> exit 0 = yes, 1 = no.

Each system has an update list of its own on the release "update-lists", and the release marked Latest must have reached
the version as well. For Linux, which got its list later, Latest counts on its own when it holds the Linux app. A question that gets no answer counts as "no": building once too
often is better than never."""
import json, re, sys, urllib.error, urllib.request

BASE = 'https://github.com/Fortuan421/Fortuan/releases'


def fetch(url, text=True):
    """(the address it ended at, the text), or None when there is no such file. Without text only the first byte is
    asked for: GitHub's file store refuses HEAD."""
    try:
        with urllib.request.urlopen(urllib.request.Request(url, headers={} if text else {'Range': 'bytes=0-0'}), timeout=60) as r:
            return r.url, r.read().decode('utf-8', 'replace') if text else ''
    except (urllib.error.URLError, TimeoutError) as e:
        print(f'is_out: {url}: {e}', file=sys.stderr)
        return None


def number(version):
    return tuple(int(x) for x in version.split('.'))


def is_out(system, version, fetch=fetch):
    # the release marked Latest must be this new too: a publish that stopped halfway can have moved the list alone,
    # and then it has to run again
    got = fetch(f'{BASE}/latest', False)
    m = re.fullmatch(r'fortuan-([0-9.]+)-build[0-9]+', got[0].rstrip('/').rsplit('/', 1)[-1]) if got else None
    if not m or number(m[1]) < number(version):
        return False
    got = fetch(f'{BASE}/download/update-lists/fortuan-native-manifest-{system}.json')
    try:
        if got and number(json.loads(got[1])['version']) >= number(version):
            return True
    except (ValueError, KeyError, TypeError, AttributeError):
        pass
    return system == 'linux' and fetch(f'{BASE}/download/{m[0]}/Fortuan-Linux.AppImage', False) is not None


if __name__ == '__main__':
    out = is_out(sys.argv[1], sys.argv[2])
    print(f'{sys.argv[1]} {sys.argv[2]}: {"out" if out else "not out"}')
    sys.exit(0 if out else 1)
