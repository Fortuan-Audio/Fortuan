#!/usr/bin/env python3
"""What Ilja chose for a version in Builds Central, put on its download page.

  release_sheet.py save --version 1.873 --sheet doc.json [--file ASSET_ID=picture.jpg]   writes docs/releases/
  release_sheet.py apply [--repo Fortuan421/Fortuan] [--dry]                              puts every sheet on its release

doc.json is the page's own record (collection sheets: headline, text, lines [{s, on}], pictures [{stock|asset, caption}]).
apply reads docs/releases/ from main (the publishing pipeline may stand on an older branch), puts a marked block above
the release's own text and leaves the rest of it alone. Running it twice changes nothing."""
import argparse, base64, json, re, shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
START, END = '<!-- builds-central -->', '<!-- /builds-central -->'


def sheet(doc, version, files):
    """The page's record as it is kept in the repository, and the pictures to copy there."""
    if not re.fullmatch(r'\d+\.\d+', version):
        raise ValueError(f'--version needs a number like 1.873: {version}')
    pictures, copies = [], {}
    for p in doc.get('pictures', []):
        if p.get('stock'):
            name = Path(p['stock']).name
            path = f'docs/store/{name}'
        else:
            source = files.get(p['asset'])
            if not source:
                raise ValueError(f'No --file for the picture {p["asset"]}')
            ext = Path(source).suffix.lower()
            if ext not in ('.jpg', '.jpeg', '.png', '.gif', '.webp'):
                raise ValueError(f'{source} is not a picture')
            path = f'docs/releases/{version}/{len(copies) + 1}{ext}'
            copies[path] = source
        pictures.append({'file': path, 'caption': p.get('caption', '')})
    lines = [l['s'].strip() for l in doc.get('lines', []) if l.get('on', True) and l['s'].strip()]
    return {'version': version, 'headline': doc.get('headline', '').strip(), 'text': doc.get('text', '').strip(),
            'lines': lines, 'pictures': pictures}, copies


def block(s, repo):
    def picture(p):
        alt = re.sub(r'[\[\]\n]', ' ', p['caption'])
        return f'![{alt}](https://github.com/{repo}/raw/main/{p["file"]})' + (f'\n*{p["caption"]}*' if p['caption'] else '')
    parts = []
    if s['headline']:
        parts.append(f'## {s["headline"]}')
    parts += [picture(p) for p in s['pictures'][:1]]
    if s['text']:
        parts.append(s['text'])
    if s['lines']:
        parts.append('### What is new\n' + '\n'.join(f'- {l}' for l in s['lines']))
    parts += [picture(p) for p in s['pictures'][1:]]
    return '\n\n'.join([START, *parts, END])


def body(old, new_block):
    rest = re.sub(re.escape(START) + '.*?' + re.escape(END), '', old or '', flags=re.S).strip()
    return new_block + ('\n\n' + rest if rest else '')


class Gh:
    def __init__(self, repo):
        self.repo = repo

    def api(self, path, *a):
        return json.loads(subprocess.run(['gh', 'api', f'repos/{self.repo}/{path}', *a], check=True,
                                         capture_output=True, text=True).stdout)

    def sheets(self):
        try:
            names = self.api('contents/docs/releases?ref=main')
        except subprocess.CalledProcessError as e:
            if 'HTTP 404' in e.stderr:
                return []
            raise
        return [json.loads(base64.b64decode(self.api(f'contents/{f["path"]}?ref=main')['content']))
                for f in names if f['name'].endswith('.json')]

    def releases(self):
        return self.api('releases?per_page=100')

    def write(self, rid, text):
        self.api(f'releases/{rid}', '-X', 'PATCH', '-f', f'body={text}')


def apply(gh, repo, dry=False):
    """The tags whose text changed."""
    sheets = gh.sheets()
    if not sheets:
        return []
    releases, changed = gh.releases(), []
    for s in sheets:
        for r in releases:
            if not re.fullmatch(rf'fortuan-{re.escape(s["version"])}-build\d+', r['tag_name']):
                continue
            new = body(r['body'], block(s, repo))
            if new.replace('\r\n', '\n') != (r['body'] or '').replace('\r\n', '\n'):
                dry or gh.write(r['id'], new)
                changed.append(r['tag_name'])
    return changed


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    s = sub.add_parser('save')
    s.add_argument('--version', required=True)
    s.add_argument('--sheet', type=Path, required=True)
    s.add_argument('--file', action='append', default=[], metavar='ASSET_ID=PATH')
    a = sub.add_parser('apply')
    a.add_argument('--repo', default='Fortuan421/Fortuan')
    a.add_argument('--dry', action='store_true')
    o = p.parse_args(argv)
    if o.cmd == 'save':
        kept, copies = sheet(json.loads(o.sheet.read_text(encoding='utf-8')), o.version, dict(f.split('=', 1) for f in o.file))
        folder = ROOT / 'docs' / 'releases'
        folder.mkdir(parents=True, exist_ok=True)
        for path, source in copies.items():
            (ROOT / path).parent.mkdir(exist_ok=True)
            shutil.copyfile(source, ROOT / path)
        (folder / f'{o.version}.json').write_text(json.dumps(kept, ensure_ascii=False, indent=1) + '\n', encoding='utf-8')
        print(folder / f'{o.version}.json')
    else:
        changed = apply(Gh(o.repo), o.repo, o.dry)
        print('Would change:' if o.dry else 'Changed:', ', '.join(changed) or 'nothing')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError) as e:
        sys.exit(getattr(e, 'stderr', None) or str(e))
