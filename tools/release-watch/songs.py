#!/usr/bin/env python3
"""Do real songs still sound as before, and did the release get heavier? (Ilja, 2 January 2027)

  python3 tools/release-watch/songs.py --render build/fortuan_native_real_songs --compare ./seal_compare [--no-app]

Renders the songs of SONGS with the real 421Thalamus and compares them with the run of the version before: every point of
the mixer (docs/sound-seal.md). It also writes a scoreboard of each release: the delay, processor time, memory and load
time of each song, and the size, start time, processor use and memory of the released app. The run before is read from
the project's package registry on GitLab.

A song that sounds different fails the job and leaves old and new side by side in songs-out/ab for Ilja's ears: a change
of sound may well be meant, but nobody should learn of it by chance. The next run compares with this one, so it fails once.
Each run also checks itself: one song with a track turned down by 0.2 dB must be noticed."""
import argparse, glob, hashlib, io, json, os, resource, shutil, subprocess, sys, tempfile, time, urllib.error, urllib.request, zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
GITLAB = 'https://gitlab.com/api/v4/projects/90964595'
LATEST = 'https://api.github.com/repos/Fortuan421/Fortuan/releases/latest'
# Never tools/test-songs/Fractals_remake (Ilja, 2 January 2027: do not use it). Their good Fractals songs are private
# (private_songs).
SONGS = ['native/app/bench/b1/*.421']
# what is compared from release to release: how much worse before it is named (share, and at least this much)
WORSE = {'delayMs': (0, 0.1), 'cpu': (0.3, 0.02), 'loadMs': (0.5, 500), 'memoryMB': (0.25, 50), 'downloadMB': (0.1, 5),
         'startSec': (0.3, 0.3), 'playCores': (0.3, 0.1), 'restCores': (0.5, 0.05)}
OUT = 'songs-out'


def get(url, timeout=600):
    with urllib.request.urlopen(url, timeout=timeout) as r:
        return r.read()


def private_songs():
    """Ilja's own songs: GitLab "Secure Files" of the project, which only its members and its jobs can read. Their sound
    never goes into the job's artifacts, which are public; only the fingerprints and numbers do."""
    token = os.environ.get('CI_JOB_TOKEN')
    if not token:
        return []

    def read(url):
        with urllib.request.urlopen(urllib.request.Request(url, headers={'JOB-TOKEN': token}), timeout=600) as r:
            return r.read()
    d, out = tempfile.mkdtemp(prefix='private-'), []
    for f in json.loads(read(f'{GITLAB}/secure_files?per_page=100')):
        if f['name'].endswith('.421'):
            out.append(os.path.join(d, os.path.basename(f['name'])))
            with open(out[-1], 'wb') as to:
                to.write(read(f'{GITLAB}/secure_files/{f["id"]}/download'))
    return sorted(out)


def package(slot, data=None):
    """The run kept for the next one, in the project's package registry (a job's own token may read and write that, but
    not list jobs). slot: 'current' or 'previous'. With data it is stored; without, read: None when there is none."""
    token = os.environ.get('CI_JOB_TOKEN')
    if not token:
        return None
    req = urllib.request.Request(f'{GITLAB}/packages/generic/songs-baseline/{slot}/baseline.zip', data=data,
                                 headers={'JOB-TOKEN': token}, method='PUT' if data else 'GET')
    try:
        with urllib.request.urlopen(req, timeout=900) as r:
            return r.read()
    except urllib.error.HTTPError as e:
        if e.code == 404 and not data:
            return None
        raise


def version_of(blob):
    return json.loads(zipfile.ZipFile(io.BytesIO(blob)).read(f'{OUT}/scoreboard.json'))['version']


def before(version, fetch=package):
    """(the run to compare with: the newest of another version, else the newest; or None, the newest run as stored)"""
    current = fetch('current')
    if current and version_of(current) != version:
        return zipfile.ZipFile(io.BytesIO(current)), current
    older = fetch('previous') or current
    return (zipfile.ZipFile(io.BytesIO(older)) if older else None), current


def keep(version, current, store=package):
    """This run becomes the one the next compares with; the last run of the version before stays beside it."""
    if current and version_of(current) != version:
        store('previous', current)
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w') as z:   # no private song's sound is among these: it was never made into a FLAC
        for f in [os.path.join(OUT, 'scoreboard.json')] + glob.glob(os.path.join(OUT, '*.seal')) + glob.glob(os.path.join(OUT, '*.flac')):
            z.write(f, f'{OUT}/{os.path.basename(f)}')
    store('current', b.getvalue())


def worse(old, new):
    """[(metric, before, now)] for what got clearly worse."""
    out = []
    for key, (share, least) in WORSE.items():
        a, b = old.get(key), new.get(key)
        if a is not None and b is not None and b - a > max(a * share, least):
            out.append((key, a, b))
    return out


def seals(compare, a, b):
    """(heard, what seal_compare says)"""
    r = subprocess.run([compare, a, b], capture_output=True, text=True)
    return r.returncode not in (0, 1), r.stdout.strip()


def render(tool, songs):
    t = time.time()
    r = subprocess.run([tool, '--out', OUT] + songs, timeout=3000)
    used = resource.getrusage(resource.RUSAGE_CHILDREN)
    print(f'rendered in {time.time() - t:.0f} s, peak memory {used.ru_maxrss / 1024:.0f} MB')
    with open(os.path.join(OUT, 'songs.json')) as f:
        return json.load(f), r.returncode, used.ru_maxrss / 1024


def song_numbers(e):
    r = e['render']
    secs = r['frames'] / r['rate']
    return {'delayMs': round(r['latencyFrames'] / r['rate'] * 1000, 3), 'cpu': round(r['renderMs'] / 1000 / secs, 4),
            'loadMs': round(e['openSec'] * 1000), 'seconds': round(secs, 1)}


def app_numbers(release):
    """The download people get: sizes of every system, and the Linux one started under a virtual screen."""
    sizes = {a['name']: round(a['size'] / 1e6, 2) for a in release['assets']}
    got = {'sizes': {n: s for n, s in sizes.items() if n in ('Fortuan-Linux.AppImage', 'Fortuan-macOS.pkg', 'Fortuan-Windows-Setup.exe')}}
    d = tempfile.mkdtemp(prefix='score-')
    image = os.path.join(d, 'app.AppImage')
    urllib.request.urlretrieve(next(a['browser_download_url'] for a in release['assets'] if a['name'] == 'Fortuan-Linux.AppImage'), image)
    os.chmod(image, 0o755)
    subprocess.run([image, '--appimage-extract'], cwd=d, check=True, capture_output=True, timeout=300)
    app = os.path.join(d, 'squashfs-root/usr/bin/fortuan')
    env = dict(os.environ, HOME=os.path.join(d, 'home'))
    os.makedirs(env['HOME'])
    screen = ['xvfb-run', '-a', '-s', '-screen 0 1600x1000x24', app]
    starts = []
    for i in range(3):
        out = os.path.join(d, f'w{i}')
        os.makedirs(out)
        t = time.time()
        subprocess.run(screen + ['--selftest-window', out], env=env, check=True, capture_output=True, timeout=180)
        starts.append(time.time() - t - 4)   # the window check itself lasts 4 s
    got['startSec'] = round(sorted(starts)[1], 2)
    subprocess.run(screen + ['--bench', 'light', '--bench-quit'], env=env, capture_output=True, timeout=600)
    reports = glob.glob(os.path.join(env['HOME'], 'Downloads', 'Fortuan performance reports', '*.json'))
    if not reports:
        raise RuntimeError('the released app wrote no benchmark report')
    with open(reports[0]) as f:
        steps = {s['key']: s for s in json.load(f)['steps'] if 'skipped' not in s}
    play = steps.get('play', {})
    rest = steps.get('idle') or steps.get('min') or {}
    got.update(playCores=play.get('cpuCores'), restCores=rest.get('cpuCores'), memoryMB=play.get('memEndMB'), steps=sorted(steps))
    return got


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--render', required=True)
    ap.add_argument('--compare', required=True)
    ap.add_argument('--no-app', action='store_true')
    a = ap.parse_args()
    os.makedirs(os.path.join(OUT, 'ab'), exist_ok=True)
    with open(os.path.join(ROOT, 'native/app/res/daw-version.txt')) as f:
        version = f.readline().strip()
    songs = [p for pattern in SONGS for p in sorted(glob.glob(os.path.join(ROOT, pattern)))]
    findings = []
    try:
        private = private_songs()
    except Exception as e:  # noqa: BLE001
        private = []
        findings.append(f'the private songs could not be read: {e}')
    hidden = {os.path.basename(p)[:-4] for p in private}
    songs += private
    got, code, memory = render(os.path.abspath(a.render), songs)
    findings += [] if code == 0 else [f'the render stopped with {code}']
    board = {'version': version, 'commit': os.environ.get('CI_COMMIT_SHA', ''), 'date': time.strftime('%Y-%m-%d %H:%M', time.gmtime()),
             'memoryMB': round(memory), 'songs': {}}
    for e, path in zip(got, songs):
        if not e['ok']:
            findings.append(f'{e["name"]} did not open or render')
            continue
        with open(path, 'rb') as f:
            board['songs'][e['name']] = dict(song_numbers(e), file=hashlib.sha256(f.read()).hexdigest()[:16])
        if e['render'].get('nonFinite'):
            findings.append(f'{e["name"]}: the sound holds values that are no numbers')
    if len(got) < len(songs):
        findings.append(f'only {len(got)} of {len(songs)} songs were reached')

    first = next(iter(board['songs']), None)
    canary = os.path.join(OUT, 'canary.seal')
    if not first or not os.path.exists(canary) or not seals(a.compare, os.path.join(OUT, first + '.seal'), canary)[0]:
        findings.append('THE CHECK IS BLIND: a track turned down by 0.2 dB was not noticed')
    else:
        print('ok   the check notices a track turned down by 0.2 dB')

    if not a.no_app:
        try:
            board['app'] = app_numbers(json.loads(get(LATEST)))
        except Exception as e:  # noqa: BLE001 - any way of not measuring is the finding
            findings.append(f'the released app could not be measured: {e}')

    try:
        old, current = before(version)
        reached = True
    except Exception as e:  # noqa: BLE001
        old, current, reached = None, None, False
        findings.append(f'the run before could not be read: {e}')
    history = []
    if not old:
        print('No run before this one: its numbers and sounds are what the next one is compared with.')
    else:
        was = json.loads(old.read(f'{OUT}/scoreboard.json'))
        history = was.get('history', [])
        board['against'] = was['version']
        print(f'against {was["version"]} of {was["date"]} UTC')
        prev = tempfile.mkdtemp(prefix='before-')
        for name, now in board['songs'].items():
            then = was['songs'].get(name)
            if not then or then['file'] != now['file']:
                print(f'new  {name}: nothing to compare with')
                continue
            old.extract(f'{OUT}/{name}.seal', prev)
            heard, said = seals(a.compare, os.path.join(prev, OUT, name + '.seal'), os.path.join(OUT, name + '.seal'))
            print(f'{"FAIL" if heard else "ok  "} {name}: {said.splitlines()[-1] if said else ""}')
            if heard:
                findings.append(f'{name} sounds different from {was["version"]} (old and new in {OUT}/ab)')
                print(said)
                if name in hidden:
                    continue
                flac = f'{OUT}/{name}.flac'
                if flac in old.namelist():
                    with open(os.path.join(OUT, 'ab', f'{name} - {was["version"]}.flac'), 'wb') as f:
                        f.write(old.read(flac))
                subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', os.path.join(OUT, name + '.wav'),
                                os.path.join(OUT, 'ab', f'{name} - {version}.flac')], check=True)
            for key, x, y in worse(then, now):
                findings.append(f'{name}: {key} went from {x} to {y}')
        shared = set(was['songs']) == set(board['songs'])
        for key, x, y in worse(was, board) if shared else []:
            findings.append(f'rendering all songs: {key} went from {x} to {y}')
        x, y = was.get('app'), board.get('app')
        if x and y:
            for key, p, q in worse(x, y):
                findings.append(f'the released app: {key} went from {p} to {q}')
            for name, size in y['sizes'].items():
                for _, p, q in worse({'downloadMB': x['sizes'].get(name)}, {'downloadMB': size}):
                    findings.append(f'{name} grew from {p} MB to {q} MB')

    for wav in glob.glob(os.path.join(OUT, '*.wav')):   # kept small for the next run's A/B
        if os.path.basename(wav)[:-4] not in hidden:
            subprocess.run(['ffmpeg', '-loglevel', 'error', '-y', '-i', wav, wav[:-4] + '.flac'], check=True)
        os.remove(wav)
    shutil.rmtree(os.path.join(OUT, 'work'), ignore_errors=True)
    line = {k: board[k] for k in ('version', 'date', 'memoryMB')}
    line.update({k: v for k, v in board.get('app', {}).items() if k != 'steps'})
    line['delayMs'] = {n: s['delayMs'] for n, s in board['songs'].items()}
    line['cpu'] = {n: s['cpu'] for n, s in board['songs'].items()}
    board['history'] = ([h for h in history if h['version'] != version] + [line])[-100:]
    board['findings'] = findings
    with open(os.path.join(OUT, 'scoreboard.json'), 'w') as f:
        json.dump(board, f, indent=1)
    if reached and board['songs']:   # not over a run that could not be read: its history would be lost
        try:
            keep(version, current)
        except Exception as e:  # noqa: BLE001
            findings.append(f'this run could not be kept for the next one: {e}')
    print(json.dumps({k: v for k, v in board.items() if k != 'history'}, indent=1))
    for line in findings:
        print('FINDING', line)
    return 1 if findings else 0


if __name__ == '__main__':
    sys.exit(main())
