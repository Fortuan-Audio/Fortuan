#!/usr/bin/env python3
"""No variable called near or far where Windows' own header is read.

windows.h turns the words near and far into nothing, so `float near = 1;` builds on Mac and Linux and stops the Windows
build, which is found out an hour later (twice: pull requests 2090 and 2152). This follows the #include lines of every
source file the Windows app is made of and names each use in a file that reaches windows.h, and in a header that is read by
such a file (perform/grow.h, 2 Jan 2027: the header itself had no windows.h, the file that read it did). Also finds a file's time
made into text without a cast: on the Mac it counts in a type std::to_string does not take; and std::array where nothing the file
reads includes <array>: other headers bring it on Linux and Mac, not on Windows. Takes a few seconds.

  python3 tools/checks/check_windows_names.py [folder]"""
import os, re, sys
from functools import lru_cache

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
SKIP = ('third_party', 'linux', 'mac', 'build')
SYSTEM = re.compile(r'^(windows|winsock2?|ws2tcpip|objbase|shlobj|shellapi|d3d\w*|dxgi\w*|mmsystem|mmdeviceapi|audioclient)\.h$', re.I)
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*["<]([^">]+)[">]', re.M)
WORD = re.compile(r'(?<![\w])(near|far)(?![\w])')
TIME = re.compile(r'to_string\(\s*(?:std::|fs::|filesystem::)*last_write_time\(.*?\)\.time_since_epoch\(\)\.count\(\)')
CODE = re.compile(r'//[^\n]*|/\*.*?\*/|R"(\w*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\'', re.S)


def text(path):
    with open(path, encoding='utf-8', errors='replace') as f:
        return f.read()


def check(root):
    places = [os.path.join(root, 'native', p) for p in ('app', 'engine', '', 'instruments', 'model', 'perform', 'third_party')]

    @lru_cache(None)
    def find(name, folder):
        for d in [folder, *places]:
            p = os.path.normpath(os.path.join(d, name))
            if os.path.isfile(p):
                return p

    reach, heads, beside = {}, {}, set()  # beside: read by a source file that reads windows.h too

    def includes(path):
        if path not in heads:
            heads[path] = INCLUDE.findall(text(path))
        return heads[path]

    def reaches(path):
        """Goes through everything the file includes, once each."""
        if path in reach:
            return reach[path]
        seen, todo = {path}, [path]
        while todo:
            p = todo.pop()
            for name in includes(p):
                if SYSTEM.match(os.path.basename(name)):
                    reach[path] = True
                    return True
                q = find(name, os.path.dirname(p))
                if q and q not in seen:
                    seen.add(q)
                    todo.append(q)
        reach[path] = False
        return False

    paths = []
    for d, folders, files in os.walk(os.path.join(root, 'native')):
        folders[:] = [f for f in folders if f not in SKIP and os.path.join(d, f) != os.path.join(root, 'native', 'tests')]  # not in the Windows app
        paths += [os.path.join(d, f) for f in files if f.endswith(('.cpp', '.c', '.h', '.inc'))]

    def all_read(path):
        seen, todo = {path}, [path]
        while todo:
            p = todo.pop()
            for name in includes(p):
                q = find(name, os.path.dirname(p))
                if q and q not in seen:
                    seen.add(q)
                    todo.append(q)
        return seen

    for p in paths:
        if p.endswith(('.cpp', '.c')) and reaches(p):
            beside |= all_read(p)

    out = []
    for p in paths:
            t = text(p)
            if TIME.search(t):
                out.append(f'{os.path.relpath(p, root)}:{t[:TIME.search(t).start()].count(chr(10)) + 1}: a file\'s time in to_string stops the Mac build: put (long long) before it')
            if 'std::array<' in t and not p.endswith('.inc') and '/tests/' not in p.replace(os.sep, '/') and not any('array' in includes(q) for q in all_read(p)):
                out.append(f'{os.path.relpath(p, root)}: std::array needs #include <array> on Windows')
            if not WORD.search(t):
                continue
            code = CODE.sub(lambda m: '\n' * m[0].count('\n') or ' ', t)
            if re.search(r'#\s*undef\s+near', code) or not WORD.search(code) or not (p in beside or reaches(p)):
                continue
            for i, line in enumerate(code.split('\n'), 1):
                m = WORD.search(line)
                if m:
                    out.append(f'{os.path.relpath(p, root)}:{i}: "{m[1]}" means nothing on Windows: give it another name')
    return out


if __name__ == '__main__':
    found = check(os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else ROOT)
    print('\n'.join(found) or 'windows names: nothing found')
    sys.exit(1 if found else 0)
