#!/usr/bin/env python3
"""Starts the image in a virtual machine and checks that the computer goes straight into the program.
  start_test.py <fortuan-system.img> <out folder> [--deb] [--only start,unplug,power,repair,simple,forgotten,install,update,first,files,web,swipe]
install: the image is a USB stick in a computer whose inside disk is laid out as a Mac's (4096-byte sectors, the Mac's own
start part, a macOS part, a part FORTUAN made in Disk Utility); the installer runs, and the Mac's parts must be the same
byte for byte afterwards; then the computer starts from its inside disk without the stick.
update: a new version from a pretended release page, with a wrong checksum, the power gone halfway, one that can't start,
and a good one; then back to the version before.
page: (with --deb, needs the internet) the image fetches what the public release page holds and restarts into it.
first: the first start after the Mac app (its two parts, no stick).
files: drives that are plugged in, ejected and pulled out, the part shared with macOS, plug-ins, and sharing with another computer.
The image itself is never written to (the machine works on a layer on top). Pictures and result.json go to the out folder.
Without /dev/kvm the machine is slow, so times are not judged there."""
import argparse, hashlib, json, os, re, shutil, socket, struct, subprocess, sys, time, uuid, zlib

ap = argparse.ArgumentParser()
ap.add_argument('image'); ap.add_argument('out'); ap.add_argument('--only', default='start,unplug,power,repair,simple,forgotten,install,update,first,files,web')
ap.add_argument('--apfs', help='a disk with a readable APFS volume in it, for "files"')
ap.add_argument('--net', action='store_true', help='"files" also fetches the free plug-ins')
ap.add_argument('--drivers', action='store_true', help="the MacBook's drivers are in the image")
ap.add_argument('--deb', action='store_true', help="Fortuan itself is in the image, not the stand-in")
a = ap.parse_args()
image, out = os.path.realpath(a.image), os.path.realpath(a.out)
os.makedirs(out, exist_ok=True)
kvm = os.access('/dev/kvm', os.W_OK)
slow = 1 if kvm else 6
bad, seen = [], {}

def check(ok, what, got=''):
    print(('ok    ' if ok else 'FAIL  ') + what + (f'  ({got})' if got != '' else ''), flush=True)
    if not ok: bad.append(what)

class Machine:
    """A PC with a 4 GB disk, an inside sound chip, a USB sound card and a battery-less power button."""
    def __init__(self, name, entry='fortuan-a', check='fortuan.check', stick=False, inside=(), image=image, outside=(), size=4, net=''):
        self.net = net; self.name, self.serial = name, f'{out}/{name}.serial.txt'
        if image is None: return self.run(None, inside, outside)
        self.disk = f'{out}/{name}.qcow2'
        subprocess.run(['qemu-img', 'create', '-q', '-f', 'qcow2', '-b', image, '-F', 'raw', self.disk, f'{size}G'], check=True)
        # the start line gets "fortuan.check" and a serial port: on a copy of the start part, never in the image
        efi = f'{out}/{name}.efi'
        with open(image, 'rb') as f, open(efi, 'wb') as o:
            f.seek(1 << 20); o.write(f.read(384 << 20))
        conf = subprocess.run(['mtype', '-i', efi, f'::loader/entries/{entry}.conf'], check=True, capture_output=True, text=True).stdout
        conf = re.sub(r'^options (.*?)\s*$', r'options \1 ' + check + ' plymouth.ignore-serial-consoles console=tty0 console=ttyS0', conf, flags=re.M)
        t = f'{out}/{name}.conf'
        open(t, 'w').write(conf); subprocess.run(['mcopy', '-o', '-i', efi, t, f'::loader/entries/{entry}.conf'], check=True)
        open(t, 'w').write('macaddr=00:90:4c:0d:f4:3e\nboardtype=0x61b\n'); subprocess.run(['mcopy', '-o', '-i', efi, t, '::fortuan/brcmfmac43602-pcie.txt'], check=True)  # not the real one
        if entry != 'fortuan-a':
            open(t, 'w').write(f'default {entry}.conf\ntimeout 0\n'); subprocess.run(['mcopy', '-o', '-i', efi, t, '::loader/loader.conf'], check=True)
        subprocess.run(['qemu-io', '-f', 'qcow2', '-c', f'write -q -s {efi} 1M 384M', self.disk], check=True)
        os.remove(efi); os.remove(t)
        shutil.copy('/usr/share/OVMF/OVMF_VARS_4M.fd', f'{out}/{name}.vars')
        self.run(stick, inside, outside)
    def run(self, stick, inside, outside=()):
        """stick: the image is a USB stick (None: there is no image). inside: [(file, serial)], inside disks with 4096-byte sectors. outside: the same for USB disks."""
        name = self.name
        if stick is None: self.disk = None
        first = (['-device', 'usb-storage,drive=d,bus=x.0,removable=on,bootindex=1'] if stick else ['-device', 'nvme,drive=d,serial=fortuan']) + ['-drive', f'if=none,id=d,format=qcow2,file={self.disk}'] if self.disk else []
        for i, (file, serial) in enumerate(inside):
            first += ['-device', f'nvme,drive=m{i},serial={serial},logical_block_size=4096,physical_block_size=4096' + (',bootindex=1' if not self.disk else ''), '-drive', f'if=none,id=m{i},format=raw,file={file}']
        for i, (file, serial) in enumerate(outside):
            first += ['-device', f'usb-storage,id=ud{i},drive=u{i},bus=x.0,serial={serial}' + (',bootindex=1' if not self.disk and not inside else ''), '-drive', f'if=none,id=u{i},format=raw,file={file}']
        if not os.path.exists(f'{out}/{name}.vars'): shutil.copy('/usr/share/OVMF/OVMF_VARS_4M.fd', f'{out}/{name}.vars')
        self.wav = {c: f'{out}/{name}.{c}.wav' for c in ('usb', 'own')}
        self.mon = f'/tmp/{name}-{os.getpid()}.sock'
        self.t0 = time.time()
        self.p = subprocess.Popen(['qemu-system-x86_64', '-machine', 'q35', '-m', '3072', '-smp', '4',
            *(['-accel', 'kvm', '-cpu', 'host'] if kvm else ['-accel', 'tcg,thread=multi', '-cpu', 'max']),
            '-drive', 'if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd', '-drive', f'if=pflash,format=raw,file={out}/{name}.vars',
            '-vga', 'none', '-device', 'virtio-vga,xres=1440,yres=900', '-display', 'none', '-device', 'qemu-xhci,id=x', *first, '-device', 'usb-kbd', '-device', 'usb-tablet',
            '-audiodev', f'wav,id=own,path={self.wav["own"]}', '-device', 'intel-hda', '-device', 'hda-output,audiodev=own',
            '-audiodev', f'wav,id=usb,path={self.wav["usb"]}', '-device', 'usb-audio,id=zoom,audiodev=usb,bus=x.0',
            '-serial', f'file:{self.serial}', '-monitor', f'unix:{self.mon},server,nowait', '-nic', self.net or 'none'],
            stdout=open(f'{out}/{name}.qemu.txt', 'w'), stderr=subprocess.STDOUT)
    def say(self, line):
        s = socket.socket(socket.AF_UNIX); s.settimeout(10); s.connect(self.mon)
        s.recv(4096); s.sendall((line + '\n').encode()); time.sleep(0.4)
        r = s.recv(65536).decode(errors='replace'); s.close(); return r
    def report(self):
        if not os.path.exists(self.serial): return None
        lines = [l for l in open(self.serial, errors='replace').read().split('\n')[:-1] if 'REPORT {' in l]
        for l in reversed(lines):
            try: return json.loads(l[l.index('{'):])
            except ValueError: pass
        return None
    def wait(self, what, ok, seconds):
        end = time.time() + seconds * slow; r = None
        while time.time() < end and self.p.poll() is None:
            r = self.report()
            if r and ok(r): return r
            time.sleep(1)
        print(f'      gave up waiting: {what}; last report: {json.dumps(r)}')
        return r or {}
    def picture(self, name, middle=False, tiles=False):
        """A picture of the screen. middle: how much of its middle is as light as a question. tiles: how much of the
        middle is as light as the words and drawings of the tiles, 0 while the screen around them is not dimmed."""
        ppm = f'{out}/{name}.ppm'
        self.say(f'screendump {ppm}'); time.sleep(1.5)
        subprocess.run(['convert', ppm, f'{out}/{name}.png'], check=True); os.remove(ppm)
        if tiles:
            b = subprocess.run(['convert', f'{out}/{name}.png', '-gravity', 'center', '-crop', '900x300+0+0', '+repage', '-depth', '8', 'gray:-'], check=True, capture_output=True).stdout
            edge = subprocess.run(['convert', f'{out}/{name}.png', '-crop', '200x500+0+200', '+repage', '-depth', '8', 'gray:-'], check=True, capture_output=True).stdout
            return 0 if max(edge) > 150 else sum(v > 170 for v in b) / len(b)
        if not middle: return f'{out}/{name}.png'
        b = subprocess.run(['convert', f'{out}/{name}.png', '-gravity', 'center', '-crop', '200x100+0+0', '+repage', '-depth', '8', 'rgb:-'], check=True, capture_output=True).stdout
        px = [b[i:i + 3] for i in range(0, len(b), 3)]
        return sum(max(p) - min(p) < 14 and 30 < min(p) < 110 for p in px) / len(px)   # the dark window
    def starting(self, name):
        """A picture while it starts: how much of the middle is the light logo, how much of the bottom left is faint words."""
        ppm = f'{out}/{name}.ppm'
        self.say(f'screendump {ppm}'); time.sleep(0.5)
        def part(crop, *more): return subprocess.run(['convert', ppm, *crop, '+repage', '-depth', '8', 'gray:-'], check=True, capture_output=True).stdout
        a = part(['-gravity', 'center', '-crop', '20%x10%+0+0']); b = part(['-gravity', 'southwest', '-crop', '30%x25%+0+0'])
        logo, words = sum(v > 200 for v in a) / len(a), sum(60 < v < 190 for v in b) / len(b)
        corner = part(['-gravity', 'northwest', '-crop', '30%x30%+0+0'])   # black there: not the firmware's words, not the program
        dark = max(corner) < 12 and words < 0.2
        if logo > 0.1 and dark: subprocess.run(['convert', ppm, f'{out}/{name}.png'], check=True)
        os.remove(ppm)
        return (logo, words) if dark else (0, 0)
    def end(self):
        if self.p.poll() is None: self.p.kill()
        self.p.wait(); os.remove(f'{out}/{self.name}.vars')
        if self.disk: os.remove(self.disk)
        if os.path.exists(self.mon): os.remove(self.mon)

def tail(path):   # how loud the last second was
    n = os.path.getsize(path); import array
    with open(path, 'rb') as f: f.seek(44 + max(0, (n - 44 - 176400) // 4 * 4)); b = f.read()
    s = array.array('h', b[:len(b) // 2 * 2]); return max((abs(v) for v in s), default=0)

def loud(path):  # QEMU leaves the wav's length at 0 when it is stopped hard: read the samples as they are
    import array
    b = open(path, 'rb').read()[44:]
    s = array.array('h', b[:len(b) // 2 * 2])
    return max((abs(v) for v in s), default=0)

do = a.only.split(',')
if {'start', 'unplug', 'power'} & set(do):
    m = Machine('start')
    try:
        app = lambda r: r.get('session') == 'active' and r.get('xorg') and ((a.deb and r.get('program_up', -1) >= 8 * slow) or ((r.get('standin') or {}).get('frames', 0) > 60 and r['standin']['sound_open']))
        pill = words = 0; end = time.time() + 60 * slow; r = None; n = 0; first = 0
        while time.time() < end and m.p.poll() is None:   # pictures of the start screen, until the program is there
            try: a1, a2 = m.starting(f'0-starting-{n:02}')
            except (OSError, subprocess.CalledProcessError): a1 = a2 = 0
            pill, words = max(pill, a1), max(words, a2); n += a1 > 0.1; first = first or (a1 > 0.1 and time.time() - m.t0)
            r = m.report()
            if r and app(r): break
        check(pill > 0.1 and words > 0.002, 'the start screen shows the logo and what is being started', f'logo {pill:.0%}, words {words:.1%}, {n} pictures from {first:.0f} s on')
        r = m.wait('the program on the screen with sound', app, 5)
        took = time.time() - m.t0; seen['start'] = r; s = r.get('standin') or {}
        if not a.deb and s.get('width') != s.get('screen_width'):   # the report can be a moment older than the window's last size
            r = m.wait('the window at its full size', lambda r: app(r) and r['standin'].get('width') == r['standin'].get('screen_width'), 10) or r; s = r.get('standin') or {}
        check(bool(r) and app(r), 'it starts straight into the program, with sound', f'{took:.0f} s' + ('' if kvm else ' without KVM'))
        if kvm: check(took < 45, 'within 45 s', f'{took:.0f} s')
        if not a.deb: check(s.get('width') == s.get('screen_width') and s.get('height') == s.get('screen_height'), 'the window fills the screen', f"{s.get('width')} x {s.get('height')}")
        check(r.get('realtime_kernel') is True, 'the kernel is a real-time one', r.get('kernel'))
        if not a.deb: check(s.get('realtime') is True, 'the sound thread has real time')
        check(r.get('root') == 'overlay' and r.get('system_locked') is True, 'the system part is locked')
        check(r.get('failed') == '', 'no service failed', r.get('failed'))
        check(r.get('awake') is True, 'fortuan-awake runs')
        check(r.get('pace') == 'active', 'fortuan-pace decides how fast the computer runs', r.get('pace'))
        check(r.get('can_suspend') in ('no', 'na') and r.get('can_hibernate') in ('no', 'na'), 'the computer cannot sleep', f"suspend {r.get('can_suspend')}, hibernate {r.get('can_hibernate')}")
        usb = [c['id'] for c in r.get('cards', []) if c['usb']]
        check(len(usb) == 1 and r.get('default_card') == usb[0], 'the USB sound card is the default', f"{r.get('default_card')} of {[c['id'] for c in r.get('cards', [])]}")
        check(all(int(x.rsplit(':', 1)[1]) == 80 for x in r.get('irq_first', '').split(',') if x) and r.get('irq_first', '') != '', "sound and USB interrupts come first", r.get('irq_first'))
        check(r.get('session_type') == 'x11,no,yes' or r.get('session_type') == 'no,x11,yes', 'the session is the one in front of the computer (the Touch Bar asks for that)', r.get('session_type'))
        check(r.get('wifi_file') is True, 'the Wi-Fi file goes from the stick to where the kernel looks')
        i = r.get('input') or {}   # Settings > System: fortuan-input.so stands between X and libinput, and sees a key that doubles
        check(i.get('in_x') is True and i.get('zone') == '/usr/share/zoneinfo/Europe/Brussels', "the trackpad's and keys' settings are in X, the clock knows its place", i)
        m.say('sendkey shift 5\nsendkey shift 5')
        r = m.wait('the double key', lambda r: (r.get('input') or {}).get('doubled', 0) > 0, 15) or r
        check((r.get('input') or {}).get('doubled', 0) > 0, 'a key that comes twice at once is noticed', r.get('input'))
        if a.drivers:
            fits = dict(re.findall(r'CHECK driver-(\S+) (\w*)', open(m.serial, errors='replace').read()))
            check(len(fits) == 5 and set(fits.values()) == {'fits'}, "the MacBook's drivers fit this kernel", fits)
            check(r.get('usb_queue_us') == 2000, 'USB sound cards have the short queue', r.get('usb_queue_us'))
        p = m.picture('1-started')
        for _ in range(5):   # the stand-in fills the screen and then draws on it: a slow machine is caught between the two
            colours = int(subprocess.run(['identify', '-format', '%k', p], capture_output=True, text=True).stdout or 0)
            if colours > 2: break
            time.sleep(1); p = m.picture('1-started')
        check(colours > (200 if a.deb else 2), 'there is a picture on the screen', f'{colours} colours')
        if a.deb:
            m.say('sendkey esc'); time.sleep(slow); m.say('sendkey spc')   # Play
            r = m.wait('Play', lambda r: r.get('playing_on') not in ('', None), 15)
            check(usb and r.get('playing_on') == usb[0], 'Space plays, through the USB sound card', r.get('playing_on')); time.sleep(slow); m.picture('1-playing')
        vol = dict(x.rsplit(':', 1) for x in r.get('volume', '').split(',') if ':' in x)
        db = lambda x: float(x[:-2]) if x and x.endswith('dB') else None
        own = [c['id'] for c in r.get('cards', []) if not c['usb']]
        check(usb and db(vol.get(usb[0])) == 0 and own and db(vol.get(own[0])) is not None and db(vol[own[0]]) <= -8.9, "every card has a volume; the computer's own starts quiet", r.get('volume'))
        ids = sorted(c['id'] for c in r.get('cards', [])); check(ids and sorted(r.get('equalizer', '').split(',')) == ids, 'every card plays through the equalizer', r.get('equalizer'))
        outs = {o['id']: o for o in (r.get('outputs') or {}).get('out', [])}
        check(sorted(outs) == ids and all(o['name'] and o['eq'] and o['usb'] == (i in usb) and o['now'] == (i in usb) for i, o in outs.items()), 'the Outputs window gets every card, with its name', outs)
        if usb:   # the power button, then Q: silence. Once more: back
            before = tail(m.wav['usb']); got = []
            for want in (lambda v: v is not None and v <= -50, lambda v: v == 0):
                m.say('system_powerdown'); m.wait('the menu', lambda r: r['windows'] == 'menu', 20); time.sleep(3 * slow); m.say('sendkey q')
                r = m.wait('the volume', lambda r: want(db(dict(x.rsplit(':', 1) for x in r.get('volume', '').split(',') if ':' in x).get(usb[0]))), 15) or r
                time.sleep(3 * slow); got.append(tail(m.wav['usb']))
            m.say('sendkey ctrl-alt-m'); r = m.wait('silence', lambda r: (db(dict(x.rsplit(':', 1) for x in r.get('volume', '').split(',') if ':' in x).get(usb[0])) or 0) <= -50, 15)
            check((db(dict(x.rsplit(':', 1) for x in r.get('volume', '').split(',') if ':' in x).get(usb[0])) or 0) <= -50, 'Control + Option + M silences everything at once', r.get('volume'))
            m.say('sendkey ctrl-alt-m'); r = m.wait('the sound again', lambda r: db(dict(x.rsplit(':', 1) for x in r.get('volume', '').split(',') if ':' in x).get(usb[0])) == 0, 15) or r
            check(got[0] <= 1 and (a.deb or got[1] > 300) and (a.deb or before > 300), 'the power button and Q silence everything, and bring it back', f'{before}, {got[0]}, {got[1]}')
        if 'unplug' in do and usb:
            m.say('device_del zoom')
            r = m.wait('the inside sound', lambda r: not any(c['usb'] for c in r['cards']) and app(r) and r['default_card'] not in ('', usb[0]), 20)
            b0 = (r.get('standin') or {}).get('sound_blocks', 0)
            check(r.get('default_card') not in ('', None, usb[0]), "USB card pulled out: the computer's own sound takes over", r.get('default_card'))
            r3 = m.wait('the sign in the corner', lambda r: 'unplugged' in r.get('notice', ''), 10)
            time.sleep(slow); p = m.picture('3-unplugged')
            w = int(subprocess.run(['identify', '-format', '%w', p], capture_output=True, text=True).stdout)
            # the corner where the sign stands: nearly black ground, light letters on it
            corner = subprocess.run(['convert', p, '-crop', f'200x24+{w - 230}+14', '+repage', '-colorspace', 'Gray', '-format', '%[fx:mean] %[fx:maxima]', 'info:'], capture_output=True, text=True).stdout.split()
            check('unplugged' in r3.get('notice', '') and len(corner) == 2 and float(corner[0]) < 0.35 and float(corner[1]) > 0.7, 'and a sign in the corner says that the USB sound card is unplugged', f"{r3.get('notice')}; corner {' '.join(corner)}")
            inside = r.get('default_card')
            r = m.wait('sound going on', lambda r: app(r) and (r.get('playing_on') == inside if a.deb else r['standin']['sound_blocks'] > b0 + 20), 20)
            check(r.get('playing_on') == inside if a.deb else (r.get('standin') or {}).get('sound_blocks', 0) > b0 + 20, 'and it plays there', r.get('playing_on') if a.deb else '')
            m.say(f'device_add usb-audio,id=zoom,audiodev=usb,bus=x.0')
            r = m.wait('the USB card again', lambda r: any(c['usb'] for c in r['cards']) and app(r) and r['default_card'] == usb[0], 20)
            if 'unplugged' in r.get('notice', ''): time.sleep(3 * slow); r = m.report()
            check(r.get('default_card') == usb[0] and r.get('notice', '') == '', 'plugged in again: it is the default again, the sign is gone', r.get('notice', ''))
            if a.deb:
                r2 = m.wait('Fortuan back on the USB card', lambda r: r.get('playing_on') == usb[0], 12)
                check(r2.get('playing_on') == usb[0], 'and Fortuan plays through it again by itself', r2.get('playing_on') or 'nothing')
                # on stage: with Live on (Shift + L) nothing may come out of the computer's own speakers
                m.say('sendkey shift-l'); time.sleep(3 * slow); m.picture('3-live')
                m.say('device_del zoom')
                r = m.wait('the card gone', lambda r: not any(c['usb'] for c in r['cards']) and r['default_card'] not in ('', usb[0]), 20)
                other = []
                for _ in range(3): time.sleep(2 * slow); r = m.report() or r; other.append(r.get('playing_on') or '')
                m.picture('3-live-unplugged')
                check(app(r) and not any(other), "Live is on, USB card pulled out: silent, nothing on the computer's own sound", other)
                m.say('device_add usb-audio,id=zoom,audiodev=usb,bus=x.0')
                r = m.wait('Fortuan back on the USB card', lambda r: r.get('playing_on') == usb[0], 20)
                check(r.get('playing_on') == usb[0], 'and back on the USB card by itself', r.get('playing_on') or 'nothing')
            seen['unplug'] = r; time.sleep(5 * slow)
        if 'power' in do:
            m.say('system_powerdown')
            r = m.wait('the menu', lambda r: r['windows'] == 'menu', 20)
            check(r.get('windows') == 'menu', 'the power button asks')
            end = time.time() + 15 * slow; share = 0
            while share < 0.004 and time.time() < end: time.sleep(2); share = m.picture('2-power-button', tiles=True)
            check(share >= 0.004, 'its tiles stand in the middle of the dimmed screen, drawn', f'{share:.1%}')
            check(m.p.poll() is None and m.report().get('session') == 'active', 'and does not switch off by itself')
            m.say('sendkey esc'); r = m.wait('the menu gone', lambda r: r['windows'] == '', 15)
            check(r.get('windows') == '', 'Escape closes it')
        if a.deb:
            log = re.findall(r'LOG (.*)', open(m.serial, errors='replace').read())
            ended = [l for l in log if l.startswith('Fortuan ended')]
            check(not ended and r.get('program', '') != '', f"Fortuan {r.get('program')} ({r.get('program_from') or 'from a file'}) ran all the time", '; '.join(ended))
            print('      what the program said:'); [print('        ' + l.strip()[:200]) for l in log[-40:]]
            print('      the sound cards in the first seconds, in tenths (card:state:process):')
            for l in re.findall(r'TRACE (.*)', open(m.serial, errors='replace').read()): print('        ' + l.strip()[:230])
            print('      who held which sound card, report by report (card:state:process; Fortuan is process ' + str(r.get('program_pid')) + '):')
            last = None
            for l in open(m.serial, errors='replace').read().split('\n'):
                if 'REPORT {' not in l: continue
                try: j = json.loads(l[l.index('{'):])
                except ValueError: continue
                now = (j.get('sound_held'), j.get('default_card'))
                if now != last: print(f"        {j.get('up')} s: held {now[0] or 'by nobody'}; default {now[1]}"); last = now
    finally:
        m.end()
    if not a.deb: check(loud(m.wav['usb']) > 300, 'the tone came out of the USB sound card', loud(m.wav['usb']))
    if 'unplug' in do and not a.deb: check(loud(m.wav['own']) > 30, "and out of the computer's own sound while it was unplugged", loud(m.wav['own']))
def mirror(disk, to):
    """What web-get asks Mozilla's page for, on a disk: the machines have no network. What it fetches is checked there, not here."""
    at = 'https://packages.mozilla.org/apt/'; shutil.rmtree(to, ignore_errors=True)
    def get(name):
        p = f'{to}/{name}'; os.makedirs(os.path.dirname(p), exist_ok=True)
        subprocess.run(['curl', '-fsSL', '--retry', '4', '--retry-all-errors', '--max-time', '300', at + name, '-o', p], check=True); return p
    get('repo-signing-key.gpg'); get('dists/mozilla/InRelease')
    all_ = [dict(l.split(': ', 1) for l in b.splitlines() if ': ' in l and l[0] != ' ') for b in open(get('dists/mozilla/main/binary-amd64/Packages')).read().split('\n\n')]
    ours = {b['Version']: b['Filename'] for b in all_ if b.get('Package') == 'firefox'}
    get(ours[subprocess.run(['sort', '-V'], input='\n'.join(ours), text=True, capture_output=True, check=True).stdout.split()[-1]])
    subprocess.run(['mcopy', '-s', '-i', disk, to, '::/apt'], check=True); shutil.rmtree(to)


if 'web' in do:
    clip = f'{out}/clip.img'   # a page with a video and a tone, on a disk of its own
    with open(clip, 'wb') as f: f.truncate(300 << 20)
    subprocess.run(['mkfs.vfat', '-S', str(4096), '-F', '32', clip], check=True, stdout=subprocess.DEVNULL)
    open(f'{out}/web.html', 'w').write('<!DOCTYPE html><title>Tutorial</title><body style="background:#111;margin:0"><video src="web.webm" autoplay loop controls style="width:100%"></video>')
    for x in (f'{out}/web.html', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'web.webm')): subprocess.run(['mcopy', '-i', clip, x, '::/' + os.path.basename(x)], check=True)
    mirror(clip, f'{out}/apt')
    m = Machine('web', check='fortuan.check=web', inside=[(clip, 'clip')])
    try:
        end = time.time() + 300 * (1 if kvm else 5); said = {}; done = set(); tone = quiet = 0
        def at(word):
            if word not in said or word in done: return False
            done.add(word); return True
        while time.time() < end and m.p.poll() is None:
            time.sleep(1); said = dict(re.findall(r'\bCHECK (\S+) (\w*)', open(m.serial, errors='replace').read() if os.path.exists(m.serial) else ''))
            if at('pipe') and a.deb: time.sleep(3); m.say('sendkey esc')
            if at('learn-ready'): m.picture('w1-learn')
            if at('window-picture'): m.picture('w2-window')
            if at('small-picture'): tone = tail(m.wav['usb']); m.picture('w3-small')
            if at('press-play'): m.say('sendkey spc')
            if at('press-stop'): m.say('sendkey spc')
    finally:
        m.end(); os.remove(clip)
    seen['web'] = said
    check(said.get('inside') == 'no', 'there is no Firefox in the image')
    check(bool(said.get('fetched')), 'the first press fetches it and checks it', said.get('fetched'))
    check(said.get('open') == 'open', 'the Web button opens the web', said.get('open'))
    check(said.get('plays') == 'Playing', 'a video plays', said.get('plays'))
    old = a.deb and said.get('knows') == 'no'
    if old: print('      this Fortuan is from before the web: its sound and the pause on Play are not checked')
    elif a.deb: check(tone > 300, 'its sound comes out of the sound card, through Fortuan', tone)
    else: check(said.get('heard') == 'yes', 'its sound arrives in the pipe Fortuan reads')
    check(said.get('cards') == '0', 'the web holds no sound card')
    check(said.get('after-sound') == '700_5', 'it runs below everything that makes sound', said.get('after-sound'))
    check(said.get('sandbox') == 'yes', "Firefox's pages are locked in")
    check(said.get('away') == 'away_small', 'put away: the small video floats on by itself', said.get('away'))
    if not old: check(said.get('paused') == 'Paused', 'the song plays: the video pauses' if a.deb else 'the video can be paused', said.get('paused'))
    check(said.get('resumed') == 'Playing', 'the song stops: the video goes on' if a.deb else 'and goes on', said.get('resumed'))
    check(said.get('back') == 'open', 'the window comes back and the small video goes', said.get('back'))
    check(said.get('closed') == 'none' and said.get('left') == '0', 'closed: nothing of it runs on', f"{said.get('closed')}, {said.get('left')} left")
    for l in re.findall(r'LOG web: (.*)', open(m.serial, errors='replace').read()): print('        ' + l.strip()[:200])
if 'swipe' in do and a.deb:   # desktops: three and four fingers on a pretended trackpad (system/usr/lib/fortuan-system/check-swipe)
    m = Machine('swipe', check='fortuan.check=swipe')
    try:
        m.wait('the program', lambda r: r.get('program_up', -1) >= 8, 60); m.say('sendkey esc')
        blue, shots, end = {}, {}, time.time() + 230 * slow
        def said(): return re.findall(r'\bCHECK swipe-(\S+) (\w*)', open(m.serial, errors='replace').read())
        while time.time() < end and m.p.poll() is None and 'end' not in dict(said()):
            for k, _ in said():
                if k in blue or k in ('rest', 'end'): continue
                p = shots[k] = m.picture(f'9-swipe-{len(blue)}-{k}')
                b = subprocess.run(['convert', p, '-resize', '200x100!', '-depth', '8', 'rgb:-'], check=True, capture_output=True).stdout
                blue[k] = sum(b[i] < 40 and 30 < b[i + 1] < 110 and b[i + 2] > 200 for i in range(0, len(b), 3)) / (len(b) // 3)
            time.sleep(0.5)
        def other(x, y):   # how much of two pictures differs
            if x not in shots or y not in shots: return -1
            i, j = (subprocess.run(['convert', shots[k], '-resize', '200x100!', '-depth', '8', 'gray:-'], check=True, capture_output=True).stdout for k in (x, y))
            return sum(abs(v - w) > 12 for v, w in zip(i, j)) / len(i)
        g = lambda k: blue.get(k, -1); seen['swipe'] = blue
        old = dict(said()).get('end') == 'none'
        for l in re.findall(r'LOG swipe: (.*)', open(m.serial, errors='replace').read()): print('        ' + l.strip()[:200])
        if old: print('      this Fortuan has no desktops yet: nothing to check')
        else:
            check(0 <= g('song') < 0.02 and other('song', 'held') > 0.1, 'three fingers held half way: the song and the Mixer are both seen', f"{other('song', 'held'):.0%} changed, {g('song'):.1%} blue before")
            check(0 <= other('song', 'back') < 0.03, 'turned back half way: the song stands as before', f"{other('song', 'back'):.1%} changed")
            check(0 <= g('mixer') < 0.02 and other('song', 'mixer') > 0.1, 'a flick goes to the Mixer', f"{other('song', 'mixer'):.0%} changed")
            check(g('blue') > 0.97, 'the next one to the other program', f"{g('blue'):.0%} of it")
            check(0.25 < g('blue-held') < 0.8, 'held half way it is half seen', f"{g('blue-held'):.0%} of it")
            check(g('blue-back') > 0.97, 'let go there again it has the screen', f"{g('blue-back'):.0%} of it")
            check(g('grab-three') > 0.97 and 0 <= g('grab-four') < 0.02, 'with "three fingers grab" three do nothing and four slide', f"{g('grab-three'):.0%}, {g('grab-four'):.0%}")
            check(0.03 < g('all') < 0.25 and other('grab-four', 'all') > 0.3, 'fingers up: all desktops at once, small', f"{g('all'):.0%} is the program")
            check(0 <= g('all-back') < 0.02 and 0 <= other('grab-four', 'all-back') < 0.05, 'fingers down: back where one was', f"{other('grab-four', 'all-back'):.1%} changed")
            rest = int(dict(said()).get('rest') or -1); check(0 <= rest < 300, 'Fortuan at rest afterwards', f'{rest / 10:.1f} % of a processor')
    finally:
        m.end()
if 'repair' in do:
    m = Machine('repair', 'fortuan-repair')
    try:
        r = m.wait('the start', lambda r: r.get('up', 0) > 0 and r['session'] != 'activating', 60); seen['repair'] = r
        time.sleep(5 * slow); m.picture('3-repair')
        check(r.get('session') == 'inactive' and r.get('xorg') is False, 'Repair starts a terminal and not the program', r.get('session'))
    finally:
        m.end()
if 'simple' in do:
    m = Machine('simple', 'fortuan-simple')   # the entry for a screen that stays dark: no graphics driver, the picture the firmware set up
    try:
        ok = lambda r: r.get('session') == 'active' and r.get('xorg') and ((a.deb and r.get('program_up', -1) >= 8 * slow) or (r.get('standin') or {}).get('frames', 0) > 20)
        r = m.wait('the program with the simple picture', ok, 90); seen['simple'] = r
        check(bool(r) and ok(r), '"Simple picture" in the start menu brings the program up without a graphics driver', r.get('graphics'))
        time.sleep(3 * slow); m.picture('6-simple-picture')
    finally:
        m.end()
if 'forgotten' in do and not a.deb:
    m = Machine('forgotten', check='fortuan.check=forgotten')
    try:
        end = time.time() + (45 + 140) * (1 if kvm else 3)
        while time.time() < end and m.p.poll() is None: time.sleep(1)
        off = m.p.poll() is not None
        said = dict(re.findall(r'\bCHECK (\S+) (\w*)', open(m.serial, errors='replace').read(), re.M)); seen['forgotten'] = said
        check(said.get('playing-battery-empty') == 'On', 'while something plays the screen stays on, even with the battery nearly empty', said.get('playing-battery-empty'))
        check(said.get('notice-low') == 'Battery_3_plug_in_the_charger', 'battery low: the sign in the corner says so', said.get('notice-low'))
        check(said.get('notice-out') == 'Battery_60_', 'charger out: a small sign with the percent stays', said.get('notice-out'))
        check(said.get('notice-charging') == 'gone', 'charger back: the sign leaves', said.get('notice-charging'))
        check(said.get('nothing-in-use') == 'Off', 'nothing in use: the screen goes dark', said.get('nothing-in-use'))
        check(said.get('after-a-note') == 'On', 'a note from a controller brings it back', said.get('after-a-note'))
        check(off and 'still-running' not in said, 'dark and the battery nearly empty: it switches off cleanly')
    finally:
        m.end()

SS = 4096   # a Mac's inside disk counts in sectors of 4096 bytes
APFS, ESP, DATA = '7C3457EF-0000-11AA-AA11-00306543ECAC', 'C12A7328-F81F-11D2-BA4B-00A0C93EC93B', 'EBD0A0A2-B9E5-4433-87C0-68B6B72699C7'
def fat(path, mb, label, files):
    """A FAT part as macOS makes it, with these files in it."""
    with open(path, 'wb') as f: f.truncate(mb << 20)
    subprocess.run(['mkfs.vfat', '-S', str(SS), '-F', '32', '-n', label, path], check=True, stdout=subprocess.DEVNULL)
    for name, data in files.items():
        d = ''
        for part in name.split('/')[:-1]:
            d += '/' + part; subprocess.run(['mmd', '-D', 's', '-i', path, '::' + d], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        open(path + '.f', 'wb').write(data); subprocess.run(['mcopy', '-i', path, path + '.f', '::/' + name], check=True); os.remove(path + '.f')
def mac_disk(path, gb, parts, last=None):
    """A disk with a list of parts as Apple writes it: the list in sectors 2 to 5, the first part at sector 6.
    last: the partition id of the last part. parts: [(megabytes or None for the rest, type, name, file with its contents or None)]. Gives [(first byte, bytes)]."""
    total = (gb << 30) // SS; lba = 6; rows = []; where = []
    with open(path, 'wb') as f:
        f.truncate(gb << 30)
        for mb, kind, name, src in parts:
            n = (mb << 20) // SS if mb else total - 5 - lba
            rows.append(uuid.UUID(kind).bytes_le + (uuid.UUID(last) if last and len(rows) == len(parts) - 1 else uuid.uuid4()).bytes_le + struct.pack('<QQQ', lba, lba + n - 1, 0) + name.encode('utf-16-le').ljust(72, b'\0'))
            where.append((lba * SS, n * SS))
            if src:
                with open(src, 'rb') as g:   # only what is not empty is written, the file stays small
                    at = 0
                    while True:
                        b = g.read(1 << 20)
                        if not b: break
                        if b.count(0) != len(b): f.seek(lba * SS + at); f.write(b)
                        at += len(b)
            lba += n
        table = b''.join(rows).ljust(128 * 128, b'\0'); guid = uuid.uuid4().bytes_le
        def header(me, other, entries):
            h = struct.pack('<8sIIIIQQQQ16sQIII', b'EFI PART', 0x10000, 92, 0, 0, me, other, 6, total - 6, guid, entries, 128, 128, zlib.crc32(table))
            h = h[:16] + struct.pack('<I', zlib.crc32(h)) + h[20:]
            return h.ljust(SS, b'\0')
        mbr = bytearray(SS); mbr[446:462] = struct.pack('<B3sB3sII', 0, b'\0\2\0', 0xEE, b'\xff\xff\xff', 1, min(total - 1, 0xFFFFFFFF)); mbr[510:512] = b'\x55\xaa'
        f.seek(0); f.write(mbr); f.write(header(1, total - 1, 2)); f.write(table)
        f.seek((total - 5) * SS); f.write(table); f.write(header(total - 1, 1, total - 5))
    return where
def mark(path, at, n):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        f.seek(at)
        while n > 0:
            b = f.read(min(n, 4 << 20)); h.update(b); n -= len(b)
    return h.hexdigest()

if 'install' in do and not a.deb:
    t = f'{out}/part'
    fat(t + '.efi', 300, 'EFI', {'EFI/APPLE/EMBEDDEDOS/FDRData': os.urandom(300000), 'EFI/APPLE/EMBEDDEDOS/combined.memboot': os.urandom(3 << 20), 'EFI/APPLE/EXTENSIONS/Firmware.scap': os.urandom(1 << 20)})
    with open(t + '.macos', 'wb') as f:   # stands for macOS: nobody here can read it, it only has to stay the same
        f.truncate(900 << 20)
        for at in (0, 100 << 20, 450 << 20, (900 << 20) - (16 << 20)): f.seek(at); f.write(os.urandom(16 << 20))
    mac_os_droppings = {'.fseventsd/fseventsd-uuid': b'1', '.Spotlight-V100/VolumeConfiguration.plist': b'x', '._.DS_Store': b'x'}
    fat(t + '.fortuan', 13 << 10, 'FORTUAN', mac_os_droppings)
    fat(t + '.files', 300, 'FORTUAN', {**mac_os_droppings, 'My songs/first.wav': b'RIFF'})
    fat(t + '.small', 300, 'FORTUAN', {})
    two = [(300, ESP, 'EFI System Partition', t + '.efi'), (900, APFS, '', t + '.macos')]
    mac = f'{out}/mac.img'
    where = mac_disk(mac, 48, two + [(None, DATA, '', t + '.fortuan')])
    mac_disk(f'{out}/files.img', 2, two + [(None, DATA, '', t + '.files')])
    mac_disk(f'{out}/two.img', 2, two + [(300, DATA, '', t + '.small'), (None, DATA, 'FORTUAN', t + '.small')])
    mac_disk(f'{out}/none.img', 2, two)
    for x in ('efi', 'macos', 'fortuan', 'files', 'small'): os.remove(f'{t}.{x}')
    before = [mark(mac, *w) for w in where[:2]] + [mark(mac, 2 * SS, 256)]; others = {x: mark(f'{out}/{x}.img', 0, 2 << 30) for x in ('files', 'two', 'none')}
    # two outside USB disks: one with somebody's files on it (it may be erased, after asking), one with an old encrypted Mac backup (Core Storage)
    outside = f'{out}/outside.img'
    with open(outside, 'wb') as f: f.truncate(13 << 30)
    subprocess.run(['sfdisk', '-q', outside], input='label: dos\ntype=c\n', text=True, check=True, stderr=subprocess.DEVNULL)
    backup = f'{out}/backup.img'
    with open(backup, 'wb') as f: f.truncate(13 << 30)
    subprocess.run(['sfdisk', '-q', backup], input=f'label: gpt\nsize=200MiB, type={ESP}\ntype=53746F72-6167-11AA-AA11-00306543ECAC\n', text=True, check=True)
    backup_was = mark(backup, 0, 4 << 20)
    m = Machine('install', check='fortuan.check=install', stick=True, inside=[(mac, 'mac')] + [(f'{out}/{x}.img', x) for x in ('files', 'two', 'none')], outside=[(outside, 'outside'), (backup, 'backup')])
    try:
        end = time.time() + 240 * (1 if kvm else 6); said = {}; shown = False; share = 0; page = 0
        while time.time() < end and m.p.poll() is None:
            time.sleep(2); text = open(m.serial, errors='replace').read() if os.path.exists(m.serial) else ''
            said = dict(re.findall(r'\bCHECK (\S+) (\w*)', text))
            if 'placepage' in said and not page:
                until = time.time() + 20 * slow
                while page < 0.004 and time.time() < until: time.sleep(2); page = m.picture('4-install-places', tiles=True)
                page = page or 1e-9; m.say('sendkey right'); time.sleep(1); m.say('sendkey ret')
            if 'dialog' in said and not shown:
                until = time.time() + 20 * slow; share = 0
                while share < 0.5 and time.time() < until: time.sleep(2); share = m.picture('4-install-question', middle=True)
                shown = True; m.say('sendkey esc')
        text = open(m.serial, errors='replace').read(); seen['install'] = said
        for l in re.findall(r'LOG ((?:files|two|none|look|go|update|places|disk): .*)', text): print('      ' + l.strip()[:230])
        for x, why in (('files', 'has files in its part FORTUAN'), ('two', 'has two parts FORTUAN'), ('none', 'has no part FORTUAN')):
            check(said.get(f'refuse-{x}') == '10' and said.get(f'refuse-go-{x}') == '10' and mark(f'{out}/{x}.img', 0, 2 << 30) == others[x], f'a disk that {why} is refused and not one byte of it changes', said.get(f'refuse-{x}'))
        check(said.get('look') == '0' and said.get('dialog') == 'shown' and share >= 0.5, 'the empty part FORTUAN of a Mac disk is found and the question is on the screen', f'{share:.0%}')
        check(page >= 0.004, 'the page with every place is on the screen', f'{page:.1%}; ' + said.get('places', ''))
        check(said.get('places') == 'BACKUPdiskMac_format_maybe_a_backup_OUTSIDEdisk_macStays_as_it_is_part', 'the empty part and the outside disk can be chosen; macOS and a disk that may hold a backup are grey', said.get('places'))
        check(said.get('refuse-backup') == '10' and said.get('refuse-go-backup') == '10' and said.get('refuse-inside') == '10' and mark(backup, 0, 4 << 20) == backup_was, 'a disk with a Mac format and the whole inside disk are refused')
        check(said.get('disk-go') == '0' and said.get('disk-again') == '2', 'an outside disk is erased and gets Fortuan', f"{said.get('disk-go')}, {said.get('disk-again')}")
        check(said.get('wrong-plan') == '10', 'nothing happens without the plan that was shown')
        check(said.get('go') == '0', 'the installer finishes', said.get('go'))
        check(said.get('look-again') == 'there' and said.get('update') == '0', 'an update of the installed Fortuan finishes, too', f"{said.get('look-again')}, {said.get('update')}")
        check(m.p.poll() is not None, 'and the computer switches off after it')
    finally:
        m.end()
    after = [mark(mac, *w) for w in where[:2]]
    check(after[0] == before[0], "the Mac's own start part is the same, byte for byte (the Touch Bar chip's software lives there)")
    check(after[1] == before[1], 'the macOS part is the same, byte for byte')
    check(mark(mac, 2 * SS, 256) == before[2], 'their two lines in the list of parts are the same, byte for byte')
    with open(mac, 'rb') as f: f.seek(2 * SS); rows = [f.read(128) for _ in range(128)]
    names = [r[56:].decode('utf-16-le').rstrip('\0') for r in rows if r[:16] != bytes(16)]
    check(names[2:] == ['FORTUAN-START', 'Fortuan', 'FORTUANSWAP'], "FORTUAN became a start part, Fortuan's own part and the shared one", ', '.join(n or '(no name)' for n in names))
    m = Machine('installed', inside=[(mac, 'mac')], image=None)
    try:
        ok = lambda r: r.get('session') == 'active' and r.get('xorg') and (r.get('standin') or {}).get('frames', 0) > 60 and r['standin']['sound_open']
        r = m.wait('the program, started from the inside disk', ok, 90); seen['installed'] = r
        said = dict(re.findall(r'\bCHECK (\S+) (\w*)', open(m.serial, errors='replace').read()))
        check(bool(r) and ok(r) and said.get('started-from') == 'nvme', 'without the stick, the computer starts Fortuan from its inside disk', said.get('started-from'))
        check(said.get('song-kept') == 'yes', 'a song made on the stick came along')
        check('FORTUANSWAP_exfat' in said.get('parts', ''), 'the part for macOS and Fortuan is there, as exFAT', said.get('parts'))
        check(r.get('slot') == 'b', 'the update went beside the version that was there', r.get('slot'))
        check(r.get('failed') == '', 'no service failed there', r.get('failed'))
        m.picture('5-from-the-inside-disk')
    finally:
        m.end()
    # the power is cut while it starts and while it runs: what the Mac starts it from must stay as it is, byte for byte
    row = rows[names.index('FORTUAN-START')] if 'FORTUAN-START' in names else None
    if row:
        lo, hi = (int.from_bytes(row[i:i + 8], 'little') * SS for i in (32, 40)); start = (lo, hi + SS - lo)
        was = mark(mac, *start); table = mark(mac, 2 * SS, 256 * 4); cut = []
        for i, after in enumerate((4, 9, 14, 20, 'running')):
            m = Machine(f'cut{i}', inside=[(mac, 'mac')], image=None)
            try:
                if after == 'running': r = m.wait('the program after the cuts', ok, 120); time.sleep(3); cut.append(bool(r) and ok(r))
                else: time.sleep(after * slow)
            finally:
                m.p.kill(); m.p.wait(); m.end()
        m = Machine('aftercuts', inside=[(mac, 'mac')], image=None)
        try:
            r = m.wait('the program after the last cut', ok, 120)
            check(cut == [True] and bool(r) and ok(r) and r.get('failed') == '', 'the power cut five times, while it starts and while it runs: it still starts', f"{cut}, {r.get('failed')}")
        finally:
            m.p.kill(); m.p.wait(); m.end()
        check(mark(mac, *start) == was and mark(mac, 2 * SS, 256 * 4) == table, 'and the part the Mac starts it from, and the list of parts, are the same, byte for byte')
    m = Machine('outside', outside=[(outside, 'outside')], image=None)
    try:
        r = m.wait('the program, started from the outside disk', ok, 90); seen['outside'] = r
        said = dict(re.findall(r'\bCHECK (\S+) (\w*)', open(m.serial, errors='replace').read()))
        check(bool(r) and ok(r) and said.get('started-from') == 'usb', 'the outside disk starts Fortuan by itself', said.get('started-from'))
    finally:
        m.end()
    for x in ('mac', 'files', 'two', 'none', 'outside', 'backup'): os.remove(f'{out}/{x}.img')
if 'files' in do and not a.deb:
    import urllib.request, zipfile
    t = f'{out}/drive'; port = 20000 + os.getpid() % 20000
    with zipfile.ZipFile(t + '.zip', 'w') as z: z.write('/bin/true', 'Tone.vst3/Contents/x86_64-linux/Tone.so'); z.writestr('Mac.vst3/Contents/MacOS/Mac', b'\xcf\xfa\xed\xfe')
    def usb(path, parts):
        """A USB disk with these parts: [(type, file)]."""
        at = 1 << 20; rows = ''
        for kind, src in parts: n = os.path.getsize(src); rows += f'start={at // 512}, size={n // 512}, type={kind}\n'; at += n
        with open(path, 'wb') as f: f.truncate(at + (1 << 20))
        subprocess.run(['sfdisk', '-q', path], input='label: gpt\n' + rows, text=True, check=True)
        at = 1 << 20
        for kind, src in parts: subprocess.run(['dd', f'if={src}', f'of={path}', 'bs=1M', f'seek={at >> 20}', 'conv=notrunc,sparse', 'status=none'], check=True); at += os.path.getsize(src); os.remove(src)
    def fat512(path, mb, label, files):
        with open(path, 'wb') as f: f.truncate(mb << 20)
        subprocess.run(['mkfs.vfat', '-F', '32', '-n', label, path], check=True, stdout=subprocess.DEVNULL)
        for name, src in files.items():
            if '/' in name: subprocess.run(['mmd', '-i', path, '::/' + name.split('/')[0]], stderr=subprocess.DEVNULL)
            subprocess.run(['mcopy', '-i', path, src, '::/' + name], check=True)
    open(t + '.song', 'w').write('hello'); fat512(t + '.efi', 64, 'EFI', {}); fat512(t + '.tour', 200, 'TOUR', {'Set/One.421': t + '.song', 'tone.zip': t + '.zip'})
    usb(f'{out}/tour.img', [(ESP, t + '.efi'), (DATA, t + '.tour')])
    outside = [(f'{out}/tour.img', 'tour')]
    if shutil.which('mkfs.hfsplus'):
        with open(t + '.hfs', 'wb') as f: f.truncate(100 << 20)
        subprocess.run(['mkfs.hfsplus', '-v', 'Apple', t + '.hfs'], check=True, stdout=subprocess.DEVNULL)
        usb(f'{out}/apple.img', [('48465300-0000-11AA-AA11-00306543ECAC', t + '.hfs')]); outside.append((f'{out}/apple.img', 'apple'))
    if a.apfs: shutil.copy(a.apfs, f'{out}/newmac.img'); outside.append((f'{out}/newmac.img', 'newmac'))
    fat(t + '.efi', 300, 'EFI', {}); fat(t + '.win', 300, 'BOOTCAMP', {'secret.421': b'x'})   # the shared part is formatted by the check itself
    mac_disk(f'{out}/inside.img', 2, [(300, ESP, 'EFI System Partition', t + '.efi'), (300, DATA, 'BOOTCAMP', t + '.win'), (300, DATA, 'FORTUANSWAP', None)])
    for x in ('efi', 'win'): os.remove(f'{t}.{x}')
    m = Machine('files', check='fortuan.check=files' + (' fortuan.net=1' if a.net else ''), inside=[(f'{out}/inside.img', 'mac')], outside=outside,
                net=f'user,model=virtio-net-pci,hostfwd=tcp:127.0.0.1:{port}-:445,hostfwd=tcp:127.0.0.1:{port + 1}-:8080', size=12 if a.net else 4)   # Windows plug-ins want 3 GB of room
    try:
        end = time.time() + (900 if a.net else 200) * (1 if kvm else 6); said = {}; pulled = shared = False; got = ''; sent = ''
        while time.time() < end and m.p.poll() is None:
            time.sleep(1); said = dict(re.findall(r'\bCHECK (\S+) (\w*)', open(m.serial, errors='replace').read() if os.path.exists(m.serial) else ''))
            if 'pull' in said and not pulled: pulled = True; m.say('device_del ud1') if len(outside) > 1 else None
            if 'share-ready' in said and not shared:   # another computer in the same network
                shared = True; open(t + '.off', 'w').write('from another Mac')
                smb = ['smbclient', '//127.0.0.1/Fortuan', said['password'], '-p', str(port), '-U', 'fortuan', '-m', 'SMB3']
                got = subprocess.run([*smb, '-c', 'ls'], capture_output=True, text=True, timeout=120).stdout
                wrong = subprocess.run([*smb[:2], 'wrong', *smb[3:], '-c', 'ls'], capture_output=True, text=True, timeout=120).returncode
                page = urllib.request.build_opener(urllib.request.ProxyHandler({}))
                try:
                    sent = page.open(urllib.request.Request(f"http://127.0.0.1:{port + 1}/{said['page']}/Phone.m4a", data=b'voice', method='PUT'), timeout=60).status
                    title = 'Send to Fortuan' in page.open(f"http://127.0.0.1:{port + 1}/{said['page']}", timeout=60).read().decode()
                except OSError as e: sent, title = str(e), False
                again = subprocess.run([*smb, '-c', f'get Recordings/Phone.m4a {t}.back; put {t}.off Songs/off.421'], capture_output=True, text=True, timeout=120)
                back = open(t + '.back').read() if os.path.exists(t + '.back') else again.stdout + again.stderr
        text = open(m.serial, errors='replace').read(); seen['files'] = said
        for l in re.findall(r'LOG ((?:drive|plug|share|get|net|windows|failed): .*)', text): print('      ' + l.strip()[:800])
        check(said.get('read') == 'hello' and said.get('write') == '0', 'a USB drive opens by itself, is read and written', f"{said.get('read')}, {said.get('write')}")
        check('BOOTCAMP' not in said.get('drives', 'BOOTCAMP') and 'EFI' not in said.get('drives', '') and 'Shared_with_macOS' in said.get('drives', '') and said.get('shared-write') == '0', 'of the inside disk only the part shared with macOS opens', said.get('drives'))
        if len(outside) > 1: check('Apple' in said.get('drives', '') and said.get('apple-write') not in ('0', None), 'a Mac OS Extended drive opens and can only be read')
        if a.apfs: check(bool(said.get('newmac')), 'files on a new Mac drive (APFS) are there', said.get('newmac'))
        check(said.get('no-other-command') not in ('0', None), 'Fortuan may eject drives as root, nothing else')
        check(said.get('plugged') == 'Tone_vst3', 'a plug-in comes out of an archive; the one for the Mac stays out', said.get('plugged'))
        check(said.get('eject') == '0' and said.get('ejected') == 'gone', 'eject closes the drive')
        r = subprocess.run(['mtype', '-i', f'{out}/tour.img@@65M', '::/From Fortuan.421'], capture_output=True, text=True).stdout
        check(r == 'back\n', 'and what was written is on it')
        if len(outside) > 1: check(said.get('pulled') == 'gone', 'a drive that is just pulled out is gone from the list')
        check(said.get('share') == '0' and all(x in got for x in ('Songs', 'Samples', 'Recordings', 'Exports', 'Plug-ins')) and wrong != 0, 'another computer sees the ready-made folders, with the password alone', ' '.join(got.split())[:160])
        check(sent == 201 and title and back == 'voice', 'a file sent from the phone page arrives in Recordings', f'{sent} {back[:120]}')
        check(said.get('arrived') == 'from' and said.get('owner') == 'fortuan', "a song put there from the other computer is Fortuan's own", f"{said.get('arrived')}, {said.get('owner')}")
        check(said.get('share-off') == '0_inactive', 'switched off, nothing listens any more', said.get('share-off'))
        if a.net:
            if 'no' in [v for k, v in said.items() if k.startswith('get-')]:   # and from the computer around it
                print('      outside:', subprocess.run('getent ahosts api.github.com; curl -sIo /dev/null -w "%{http_code} %{remote_ip} %{errormsg}" --max-time 20 https://api.github.com/; ip -4 route', shell=True, capture_output=True, text=True).stdout.replace('\n', ' | '))
            gets = {k[4:]: v for k, v in said.items() if k.startswith('get-')}
            check(sum(v == 'here' for v in gets.values()) >= len(gets) - 1 and gets, 'the free plug-ins are fetched from their makers', gets)
            check(said.get('windows') == 'on', 'Windows plug-ins can be switched on', said.get('windows'))
            check(said.get('windows-side') == 'runs', "yabridge's Windows side runs in that Wine", said.get('windows-side'))
        check(said.get('failed') == '' and said.get('finished') == 'yes', 'no service failed', said.get('failed'))
    finally:
        m.end()
    for x in os.listdir(out):
        if x.startswith('drive.') or x in ('tour.img', 'apple.img', 'newmac.img', 'inside.img'): os.remove(f'{out}/{x}')
if 'update' in do and not a.deb:
    rel = f'{out}/release'; os.makedirs(rel)
    def options(path):   # the new version is checked too: its start line gets the same words
        c = subprocess.run(['mtype', '-i', f'{path}@@1M', '::loader/entries/fortuan-a.conf'], check=True, capture_output=True, text=True).stdout
        open(path + '.c', 'w').write(re.sub(r'^options (.*?)\s*$', r'options \1 fortuan.check=update plymouth.ignore-serial-consoles console=tty0 console=ttyS0', c, flags=re.M))
        subprocess.run(['mcopy', '-o', '-i', f'{path}@@1M', path + '.c', '::loader/entries/fortuan-a.conf'], check=True); os.remove(path + '.c')
    def release(name, version, file, digest=None, size=None, holds=None):
        d = digest or subprocess.run(['sha256sum', file], check=True, capture_output=True, text=True).stdout.split()[0]
        json.dump({'tag_name': f'fortuan-{version}-build1', 'assets': [{'name': 'Fortuan-OS-MacBook.img.xz', 'size': size or os.path.getsize(file), 'digest': 'sha256:' + d,
                   'browser_download_url': f'file:///run/fortuan/release/{os.path.basename(file)}'}]
                   + ([{'name': 'Fortuan-OS-MacBook.version', 'browser_download_url': f'file:///run/fortuan/release/{name}.version'}] if holds else [])}, open(f'{rel}/{name}.json', 'w'))
        if holds: open(f'{rel}/{name}.version', 'w').write(f'{holds} sha256:{d}\n')
        return d
    t = f'{out}/new.img'; shutil.copy(image, t); options(t)
    with open(f'{rel}/good.xz', 'wb') as o: subprocess.run(['xz', '-T0', '-0', '-c', t], stdout=o, check=True)
    start = int(re.search(r'start=\s*(\d+).*\n?$', subprocess.run(['sfdisk', '-d', t], check=True, capture_output=True, text=True).stdout.strip()).group(1)) * 512
    open(f'{out}/junk', 'wb').write(os.urandom(120 << 20))   # its checksum is right, but no computer can start it
    r = subprocess.run(['debugfs', '-w', '-f', '-', f'{t}?offset={start}'], input=f'rm system/a.squashfs\nwrite {out}/junk system/a.squashfs\n', text=True, capture_output=True); os.remove(f'{out}/junk')
    with open(f'{rel}/broken.xz', 'wb') as o: subprocess.run(['xz', '-T0', '-0', '-c', t], stdout=o, check=True)
    os.remove(t)
    d = release('good', '2.0', f'{rel}/good.xz', holds='2.0'); release('stale', '2.0', f'{rel}/good.xz', holds='1.0'); release('broken', '1.5', f'{rel}/broken.xz'); release('same', '1.0', f'{rel}/good.xz', d)
    release('wrong', '2.0', f'{rel}/good.xz', '0' * 64); release('huge', '2.0', f'{rel}/good.xz', d, 900 * 10**9)
    disk = f'{out}/release.img'
    with open(disk, 'wb') as f: f.truncate(sum(os.path.getsize(f'{rel}/{x}') for x in os.listdir(rel)) * 11 // 10 + (64 << 20))
    subprocess.run(['mkfs.ext4', '-q', '-d', rel, disk], check=True); shutil.rmtree(rel)
    m = Machine('update', check='fortuan.check=update', inside=[(disk, 'release')], size=8)
    try:
        end = time.time() + 420 * (1 if kvm else 6); shots = 0
        while time.time() < end and m.p.poll() is None: time.sleep(2)
        if m.p.poll() is None: m.picture('7-update-stuck')
        text = open(m.serial, errors='replace').read(); said = dict(re.findall(r'\bCHECK (\S+) (\w*)', text)); seen['update'] = said
        for l in re.findall(r'LOG ((?:look|get): .*)', text): print('      ' + l.strip()[:230])
        check(said.get('same') == '10', 'the version that is there already is not offered again')
        check(said.get('huge') == '10', 'a download that does not fit is refused before it starts')
        check(said.get('stale') == '10', "a release that still carries the image of the one before is not downloaded", said.get('stale'))
        check(said.get('wrong') == '10' and said.get('wrong-lines') == 'fortuan_a_conf', 'a damaged download changes nothing', said.get('wrong-lines'))
        check(said.get('back-none') == '10', 'no version before: going back is refused')
        check(said.get('step-2') == 'a' and said.get('cut-lines') == 'fortuan_a_conf', 'the power gone halfway: the version before starts, alone in the list', said.get('cut-lines'))
        check(said.get('broken') == '0' and said.get('broken-lines') == 'fortuan_a_conf_fortuan_b_3_conf', 'a new version gets three tries', said.get('broken-lines'))
        check(said.get('step-3') == 'a' and said.get('fell-back-lines') == 'fortuan_a_conf' and said.get('failed-told') == '1_5', 'one that cannot start is left after them, taken out, and named', f"{said.get('fell-back-lines')}, {said.get('failed-told')}")
        check(said.get('good') == '0' and said.get('step-4') == 'b', 'a good one is installed and starts', said.get('good-lines'))
        check(said.get('too-early') == '10', 'while it is on trial, the version before it cannot be overwritten')
        check(said.get('kept-lines') == 'fortuan_a_conf_fortuan_b_conf' and said.get('trial-over') == 'yes', 'it ran steadily, so it is kept', said.get('kept-lines'))
        check(said.get('back') == '0' and said.get('step-5') == 'a', 'the version before can be chosen again and starts')
        check(m.p.poll() is not None, 'and the computer switches off after it')
    finally:
        m.end()
    os.remove(disk)
if 'page' in do and a.deb:
    m = Machine('page', check='fortuan.check=page', size=14, net='user,model=virtio-net-pci')
    try:
        end = time.time() + 900; text = ''; said = {}
        while time.time() < end and m.p.poll() is None:
            time.sleep(2); text = open(m.serial, errors='replace').read() if os.path.exists(m.serial) else ''; said = dict(re.findall(r'\bCHECK (\S+) (\w*)', text))
            if said.get('page-get', '0') != '0': break
            # versions before 1.866 have no updater and no word for this check: there it ends once Fortuan itself runs in them
            v = re.search(r'LOG page: DONE=([\d.]+)', text)
            if v and tuple(map(int, v[1].split('.'))) < (1, 866) and 'page-lines' in said:
                r = m.report() or {}
                if r.get('slot') == 'b' and r.get('program_up', 0) > 20: break
        if m.p.poll() is None: m.picture('9-page')
        r = m.report() or {}; seen['page'] = [said, r]
        for l in re.findall(r'LOG ((?:page|net): .*)' if said.get('page-get') != '0' else r'LOG (page: .*)', text): print('      ' + l.strip()[:230])
        v = (re.search(r'LOG page: DONE=([\d.]+)', text) or [0, ''])[1]
        check(said.get('page-look') == '0', 'the public release page offers a newer Fortuan OS')
        check(said.get('page-get') == '0' and said.get('page-lines') == 'fortuan_a_conf_fortuan_b_3_conf', 'it is fetched, checked and put beside the running one', f"{v} {said.get('page-lines')}")
        if v and tuple(map(int, v.split('.'))) < (1, 866):
            check(r.get('slot') == 'b' and r.get('program', '').startswith(v) and r.get('program_up', 0) > 20, 'and Fortuan runs from there after the restart', f"{r.get('program')}")
        else:
            check(v and said.get('page-b', '').startswith(v.replace('.', '_')), 'the computer restarts into it', said.get('page-b'))
            check(said.get('page-kept') == 'fortuan_a_conf_fortuan_b_conf', 'Fortuan runs steadily there, so it is kept', said.get('page-kept'))
    finally:
        m.end()
if 'first' in do and not a.deb:
    import zipfile
    t = f'{out}/one'; fat(t + '.efi', 300, 'EFI', {'EFI/APPLE/EMBEDDEDOS/FDRData': os.urandom(300000)})
    with open(t + '.macos', 'wb') as f: f.truncate(900 << 20); f.seek(100 << 20); f.write(os.urandom(16 << 20))
    his = str(uuid.uuid4()); files = {}
    with zipfile.ZipFile(os.path.join(os.path.dirname(image), 'Fortuan-OS-MacBook.zip')) as z: files = {n: z.read(n) for n in z.namelist()}
    for n, c in (('first', 'fortuan.check=first'), ('a', 'fortuan.check')):
        k = f'loader/entries/fortuan-{n}.conf'; files[k] = re.sub(r'^options (.*?)\s*$', r'options \1 ' + c + ' plymouth.ignore-serial-consoles console=tty0 console=ttyS0', files[k].decode(), flags=re.M).encode()
    files['fortuan/first.txt'] = his.upper().encode() + b'\n'
    fat(t + '.start', 2048, 'FORTUANMAC', files); fat(t + '.fortuan', 13 << 10, 'FORTUAN', {'.fseventsd/fseventsd-uuid': b'1', '.com.apple.timemachine.donotpresent': b''}); del files
    one = f'{out}/one.img'
    where = mac_disk(one, 18, [(300, ESP, 'EFI System Partition', t + '.efi'), (900, APFS, '', t + '.macos'), (2048, DATA, '', t + '.start'), (None, DATA, '', t + '.fortuan')], last=his)
    for x in ('efi', 'macos', 'start', 'fortuan'): os.remove(f'{t}.{x}')
    before = [mark(one, *w) for w in where[:2]] + [mark(one, 2 * SS, 256)]
    m = Machine('first', inside=[(one, 'mac')], image=None)
    try:
        ok = lambda r: r.get('session') == 'active' and r.get('xorg') and (r.get('standin') or {}).get('frames', 0) > 60
        end = time.time() + 150 * slow; said = {}; shown = False
        while time.time() < end and m.p.poll() is None and not ok(m.report() or {}):
            time.sleep(2); said = dict(re.findall(r'\bCHECK (\S+) (\w*)', open(m.serial, errors='replace').read() if os.path.exists(m.serial) else ''))
            if 'first-ended' in said and not shown: shown = True; m.picture('8-first-start')
        r = m.report() or {}; time.sleep(8 * slow); said = dict(re.findall(r'\bCHECK (\S+) (\w*)', open(m.serial, errors='replace').read())); seen['first'] = [said, r]
        if not ok(r): m.picture('8-first-stuck'); print('      ' + '\n      '.join(re.findall(r'LOG first: (.*)', open(m.serial, errors='replace').read())))
        cut = re.findall(r'CHECK halfway-(\w+)', open(m.serial, errors='replace').read())
        check(cut == ['ebd0a0a2', '0fc63daf'], 'the power gone twice on the way, after the parts got their kind and after they were emptied', ', '.join(cut))
        check(said.get('first-ended') == 'installed', 'first start after the Mac app: the system moves into the part it was given', said.get('first-ended'))
        check(ok(r), 'and starts from there by itself')
        check(said.get('parts') == 'FORTUAN_START_vfat_Fortuan_ext4', 'both parts have their kind and name', said.get('parts'))
        check(r.get('failed') == '', 'no service failed there', r.get('failed'))
    finally:
        m.end()
    after = [mark(one, *w) for w in where[:2]] + [mark(one, 2 * SS, 256)]
    check(after == before, "macOS, the Mac's own start part and their lines in the list are the same, byte for byte")
    os.remove(one)
json.dump({'failed': bad, 'kvm': kvm, 'reports': seen}, open(f'{out}/result.json', 'w'), indent=1)
print(f'{len(bad)} failed'); sys.exit(1 if bad else 0)
