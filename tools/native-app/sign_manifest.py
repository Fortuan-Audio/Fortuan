#!/usr/bin/env python3
"""Our seal on the update lists: every file entry gets "sig", an Ed25519 signature the app checks (updater.cpp signedText).

  sign_manifest.py list.json            sign it in place
  sign_manifest.py --public             print the public half of UPDATE_SIGNING_KEY

The private key is the CI variable UPDATE_SIGNING_KEY (base64 of 32 bytes). The public half is in native/app/res/update-key.txt.
While that file holds no key nothing has to be signed; once it does, publishing without the matching private key stops,
because installed copies would refuse the list."""
import base64, json, os, subprocess, sys, tempfile
from pathlib import Path

# UPDATE_KEY_FILE: the tests name another file, so they need no real key
PUBLIC = Path(os.environ.get('UPDATE_KEY_FILE') or Path(__file__).resolve().parents[2] / 'native/app/res/update-key.txt')
BLOCKS = {'': 'mac-arm64', 'macx64': 'mac-x64', 'win': 'win-x64', 'linux': 'linux-x64'}
DER = bytes.fromhex('302e020100300506032b657004220420')  # a raw Ed25519 seed as openssl reads it


def wanted(path=PUBLIC):
    lines = path.read_text(encoding='utf-8').split('\n') if path.is_file() else []
    return next((l.strip() for l in lines if l.strip() and not l.startswith('#')), '')


def openssl(seed, args, data=b''):
    with tempfile.TemporaryDirectory() as tmp:
        key, msg = os.path.join(tmp, 'key'), os.path.join(tmp, 'msg')
        with open(os.open(key, os.O_WRONLY | os.O_CREAT, 0o600), 'wb') as f:
            f.write(DER + seed)
        Path(msg).write_bytes(data)
        a = [x.format(key=key, msg=msg) for x in args]
        return subprocess.run(['openssl', *a], check=True, capture_output=True).stdout


def seed_of(text):
    seed = base64.b64decode(text.strip())
    if len(seed) != 32:
        raise SystemExit('UPDATE_SIGNING_KEY is not 32 bytes of base64')
    return seed


def public_of(seed):
    return base64.b64encode(openssl(seed, ['pkey', '-in', '{key}', '-inform', 'DER', '-pubout', '-outform', 'DER'])[-32:]).decode()


def text(platform, m, block):
    return f'fortuan-update-1\n{platform}\n{m["version"]}\n{int(m["build"])}\n{block["url"]}\n{block["sha256"]}\n{int(block["size"])}\n'


def sign(m, key=None, public=None):
    key = os.environ.get('UPDATE_SIGNING_KEY', '') if key is None else key
    public = wanted() if public is None else public
    if not key:
        if public:
            raise SystemExit('UPDATE_SIGNING_KEY is missing: installed copies would refuse an unsigned update list')
        return m
    try:
        seed = seed_of(key)
        public_of(seed)
    except (SystemExit, ValueError, subprocess.CalledProcessError) as e:
        if public:
            raise
        # the app holds no seal yet: a key that cannot be used must not stop a release
        print(f'::warning title=Update seal::UPDATE_SIGNING_KEY cannot be used, so this list goes out unsealed: {e}')
        return m
    if public and public_of(seed) != public:
        raise SystemExit('UPDATE_SIGNING_KEY does not belong to native/app/res/update-key.txt')
    for name in ('macx64', 'win', 'linux'):
        if name in m:
            m[name] = dict(m[name])  # the Apple and Intel entries may be one object
    for name, platform in BLOCKS.items():
        block = m[name] if name and name in m else m if not name and 'url' in m else None
        if block is not None:
            sig = openssl(seed, ['pkeyutl', '-sign', '-rawin', '-inkey', '{key}', '-keyform', 'DER', '-in', '{msg}'],
                          text(platform, m, block).encode())
            block['sig'] = base64.b64encode(sig).decode()
    return m


def sign_file(path):
    p = Path(path)
    p.write_text(json.dumps(sign(json.loads(p.read_text(encoding='utf-8'))), ensure_ascii=False, indent=1), encoding='utf-8')


if __name__ == '__main__':
    if sys.argv[1] == '--public':
        print(public_of(seed_of(os.environ.get('UPDATE_SIGNING_KEY', ''))))
    else:
        sign_file(sys.argv[1])
