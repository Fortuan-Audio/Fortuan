#!/usr/bin/env python3
"""No merge conflict marks left in a file (pull request 2154 put some in the app), and the build files can be read."""
import os, re, subprocess, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
MARK = re.compile(r'^(<{7} |>{7} |\|{7} )', re.M)


def conflicts(name, text):
    return [f'{name}:{text.count(chr(10), 0, m.start()) + 1}: a merge conflict is left here' for m in MARK.finditer(text)]


def unreadable(name, text):
    try:
        import yaml
    except ImportError:
        return []   # not on every machine; GitLab itself refuses a file it cannot read

    class Loader(yaml.SafeLoader):
        pass
    Loader.add_constructor('!reference', lambda loader, node: loader.construct_sequence(node))
    try:
        yaml.load(text, Loader)
    except yaml.YAMLError as e:
        return [f'{name}: cannot be read: {e}']
    return []


def main():
    found = []
    for name in subprocess.run(['git', 'ls-files', '-z'], cwd=ROOT, check=True, capture_output=True, text=True).stdout.split('\0'):
        path = os.path.join(ROOT, name)
        if not name or not os.path.isfile(path) or os.path.getsize(path) > 4_000_000:
            continue
        with open(path, 'rb') as f:
            raw = f.read()
        if b'\0' in raw[:4096]:
            continue
        text = raw.decode('utf-8', 'replace')
        found += conflicts(name, text)
        if name == '.gitlab-ci.yml' or (name.startswith('.github/workflows/') and name.endswith('.yml')):
            found += unreadable(name, text)
    print('\n'.join(found) or 'files: nothing found')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())
