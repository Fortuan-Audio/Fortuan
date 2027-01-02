#!/usr/bin/env python3
"""Broken files thrown at every reader of the app (native/fuzz): songs, MIDI, sound files, instruments, other programs' songs.

  python3 tools/native-lab/fuzz_check.py <fortuan_fuzz> <work folder> [--seconds 50] [--jobs 4] [--only sound,midi]

First every file that broke a reader once (native/fuzz/found/<reader>/), then each reader gets files made from good ones by
changing them, steered towards code that was not reached yet, for so many seconds. A crash, a read past the end, an endless
loop (over 10 s) or a call for more than 2 GB fails, and the file that did it lies in <work folder>/<reader>/. Put it into
found/ once the reader is repaired."""
import argparse, concurrent.futures as cf, gzip, io, json, math, os, pathlib, re, shutil, struct, subprocess, sys, zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
NATIVE = ROOT / "native"

def wav(rate=44100, ch=2, bits=16, n=600, fmt=1, extra=b""):
    v = [int(9000 * math.sin(i / 9)) for i in range(n * ch)]
    if fmt == 3: d = b"".join(struct.pack("<f", x / 32768) for x in v)
    elif bits == 24: d = b"".join(struct.pack("<i", x * 256)[:3] for x in v)
    else: d = struct.pack("<%dh" % len(v), *v)
    f = struct.pack("<HHIIHH", fmt, ch, rate, rate * ch * bits // 8, ch * bits // 8, bits)
    body = b"WAVEfmt " + struct.pack("<I", 16) + f + extra + b"data" + struct.pack("<I", len(d)) + d
    return b"RIFF" + struct.pack("<I", len(body)) + body

def aiff(n=300):
    d = struct.pack(">%dh" % n, *[int(9000 * math.sin(i / 9)) for i in range(n)])
    comm = b"COMM" + struct.pack(">IhIh", 18, 1, n, 16) + bytes.fromhex("400eac44000000000000")
    body = b"AIFF" + comm + b"SSND" + struct.pack(">III", len(d) + 8, 0, 0) + d
    return b"FORM" + struct.pack(">I", len(body)) + body

def midi():
    def tr(b): return b"MTrk" + struct.pack(">I", len(b)) + b
    a = tr(b"\0\xff\x51\x03\x07\xa1\x20\0\xff\x58\x04\x04\x02\x18\x08\x83\x60\xff\x51\x03\x06\x1a\x80\0\xff\x2f\0")
    b = tr(b"\0\xff\x03\x04Lead\0\x90\x3c\x64\x81\x70\x3c\0\0\xe0\0\x50\x10\xd0\x40\x10\xb0\x4a\x33\0\x90\x40\x64\x60\x80\x40\0\0\xff\x2f\0")
    return b"MThd" + struct.pack(">IHHH", 6, 1, 2, 480) + a + b

def soundfont():
    def ck(i, d): return i + struct.pack("<I", len(d)) + d + (b"\0" if len(d) & 1 else b"")
    def ls(k, *c): return ck(b"LIST", k + b"".join(c))
    s = struct.pack("<200h", *[int(9000 * math.sin(i / 5)) for i in range(200)])
    nm = lambda x: x.encode().ljust(20, b"\0")
    gen = lambda *g: b"".join(struct.pack("<HH", a, b & 0xffff) for a, b in g)
    pdta = [ck(b"phdr", nm("One") + struct.pack("<HHHIII", 0, 0, 0, 0, 0, 0) + nm("EOP") + struct.pack("<HHHIII", 0, 0, 1, 0, 0, 0)),
            ck(b"pbag", struct.pack("<HHHH", 0, 0, 1, 0)), ck(b"pmod", b"\0" * 10), ck(b"pgen", gen((41, 0), (0, 0))),
            ck(b"inst", nm("I") + struct.pack("<H", 0) + nm("EOI") + struct.pack("<H", 1)),
            ck(b"ibag", struct.pack("<HHHH", 0, 0, 4, 0)), ck(b"imod", b"\0" * 10), ck(b"igen", gen((43, 0x7f00), (54, 1), (8, 9000), (53, 0), (0, 0))),
            ck(b"shdr", nm("S") + struct.pack("<IIIIIBbHH", 0, 150, 20, 120, 44100, 60, 0, 0, 1) + nm("EOS") + b"\0" * 26)]
    body = b"sfbk" + ls(b"INFO", ck(b"ifil", struct.pack("<HH", 2, 1)), ck(b"INAM", b"Test\0\0")) + ls(b"sdta", ck(b"smpl", s)) + ls(b"pdta", *pdta)
    return b"RIFF" + struct.pack("<I", len(body)) + body

ALS = """<?xml version="1.0" encoding="UTF-8"?><Ableton MajorVersion="5" MinorVersion="11.0_433" Creator="Ableton Live 11.0"><LiveSet><Tracks>
<MidiTrack Id="8"><Name><EffectiveName Value="Bass"/></Name><Color Value="3"/><TrackGroupId Value="-1"/><DeviceChain><Mixer><Volume><Manual Value="0.7"/><AutomationTarget Id="11"/></Volume><Pan><Manual Value="0"/></Pan></Mixer>
<MainSequencer><ClipTimeable><ArrangerAutomation><Events><MidiClip Id="0" Time="0"><CurrentStart Value="0"/><CurrentEnd Value="4"/><Loop><LoopStart Value="0"/><LoopEnd Value="4"/><StartRelative Value="0"/><LoopOn Value="true"/></Loop><Name Value="a"/>
<Notes><KeyTracks><KeyTrack Id="0"><Notes><MidiNoteEvent Time="0" Duration="0.5" Velocity="100" NoteId="1"/></Notes><MidiKey Value="48"/></KeyTrack></KeyTracks></Notes></MidiClip></Events></ArrangerAutomation></ClipTimeable></MainSequencer></DeviceChain>
<AutomationEnvelopes><Envelopes><AutomationEnvelope Id="0"><EnvelopeTarget><PointeeId Value="11"/></EnvelopeTarget><Automation><Events><FloatEvent Id="0" Time="-63072000" Value="0.7"/><FloatEvent Id="1" Time="2" Value="0.2"/></Events></Automation></AutomationEnvelope></Envelopes></AutomationEnvelopes></MidiTrack>
</Tracks><MasterTrack><DeviceChain><Mixer><Tempo><Manual Value="122"/></Tempo></Mixer></DeviceChain></MasterTrack></LiveSet></Ableton>"""
DAW = """<?xml version="1.0" encoding="UTF-8"?><Project version="1.0"><Application name="Test" version="1"/><Transport><Tempo unit="bpm" value="122" id="t"/><TimeSignature denominator="4" numerator="4"/></Transport>
<Structure><Track contentType="notes" id="a" name="Bass" color="#ff0000"><Channel audioChannels="2" id="c" role="regular" destination="m"><Volume unit="linear" value="0.5" id="v"/><Pan unit="normalized" value="0.5"/></Channel></Track><Track id="mt" name="Master"><Channel id="m" role="master"/></Track></Structure>
<Arrangement id="r"><Lanes timeUnit="beats"><Lanes track="a"><Clips><Clip time="0" duration="4" playStart="0"><Notes><Note time="0" duration="1" channel="0" key="48" vel="0.8"/></Notes></Clip></Clips><Points unit="linear"><Target parameter="v"/><RealPoint time="0" value="0.5"/><RealPoint time="3" value="0.1"/></Points></Lanes></Lanes></Arrangement></Project>"""

RPP = b"""<REAPER_PROJECT 0.1 "7.0/linux" 1700000000
  TEMPO 122 4 4
  SAMPLERATE 48000 0 0
  MASTER_VOLUME 1 0 -1 -1 1
  <TEMPOENVEX
    PT 0 122 1 262148 0 1
    PT 4 90 0
  >
  <TRACK {A}
    NAME "Bass one"
    PEAKCOL 16576
    VOLPAN 0.5 -0.2 -1 -1 1
    MUTESOLO 0 0 0
    ISBUS 1 1
    AUXRECV 0 0 0.5 0 0 0 0 0 0 -1:U 0 -1 ''
    <VOLENV2
      ACT 1 -1
      PT 0 1 0
      PT 2 0.2 2 0 0 0 0.5
    >
    <ITEM
      POSITION 0
      LENGTH 2
      LOOP 1
      FADEIN 1 0.01 0 1 0 0 0
      NAME a
      <SOURCE MIDI
        HASDATA 1 960 QN
        E 0 90 30 64
        E 480 80 30 00
        <X 0 0
          /wNhYmM=
        >
        E 480 b0 7b 00
      >
    >
    <ITEM
      POSITION 2
      LENGTH 1
      PLAYRATE 1.5 1 -2 -1 0 0.0025
      SOFFS 0.1
      <SOURCE SECTION
        LENGTH 1
        <SOURCE WAVE
          FILE "a.wav"
        >
      >
    >
  >
>
"""

def seeds(work):
    def put(kind, name, b):
        p = work / "seeds" / kind; p.mkdir(parents=True, exist_ok=True); (p / name).write_bytes(b)
    small = zipfile.ZipFile(NATIVE / "app/bench/b1/bench-B1-light.421")
    put("song", "light.421", (NATIVE / "app/bench/b1/bench-B1-light.421").read_bytes())
    texts = sorted((i for i in small.infolist() if i.filename.startswith("obj/") or i.filename == "manifest.json"), key=lambda i: i.file_size)
    for k, i in enumerate(texts[:6]): put("json", "o%d" % k, small.read(i))
    put("json", "small", b'{"a":[1,-2.5e3,true,null,"\\u00e9\\ud83d\\ude00"],"b":{"c":""}}')
    put("edits", "ops", b'{"ops":[{"o":"set","p":["song","bpm"],"v":90},{"o":"ins","p":["song","tracks",0,"clips",0],"v":{"id":"c"}},{"o":"rm","p":["song","tracks",0]},{"o":"del","p":["song","bpm"]}]}')
    head = b"AUDIOLAB" + struct.pack("<II", 1, 0)
    js = b'{"format":"audiolab","formatVersion":1,"name":"x","project":{"bpm":120,"tracks":[]},"audio":[]}'
    put("audiolab", "small", gzip.compress(b"AUDIOLAB" + struct.pack("<II", 1, len(js)) + js, mtime=0))
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w") as z: z.writestr("mimetype", "x"); z.writestr("a", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" * 9, zipfile.ZIP_DEFLATED)
    put("zip", "small", b.getvalue())
    put("midi", "a.mid", midi())
    for n, w in {"16": wav(), "24": wav(bits=24, ch=1), "f": wav(bits=32, fmt=3), "8ch": wav(ch=8, n=60),
                 "loop": wav(extra=b"acid" + struct.pack("<IIHHfIHHf", 24, 0, 60, 0, 0.0, 4, 4, 4, 122.0) + b"smpl" + struct.pack("<10I6I", 60, 0, 0, 0, 60, 0, 0, 0, 1, 0, 0, 0, 10, 500, 0, 0))}.items():
        put("sound", n + ".wav", w)
    put("sound", "a.aif", aiff())
    for f in sorted((NATIVE / "app/tests/data").iterdir()):
        if f.is_file() and f.stat().st_size < 200000: put("sound", f.name, f.read_bytes())
    if shutil.which("ffmpeg"):
        src = work / "tone.wav"; src.write_bytes(wav(n=4000))
        for ext, codec in {"flac": ["-c:a", "flac"], "mp3": ["-c:a", "libmp3lame"], "ogg": ["-c:a", "libvorbis"], "m4a": ["-c:a", "aac"]}.items():
            o = work / ("tone." + ext)
            if subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", src, *codec, o]).returncode == 0: put("sound", o.name, o.read_bytes())
    put("soundfont", "a.sf2", soundfont())
    put("sfz", "a.sfz", b"<control> default_path=s/\n<global> ampeg_release=0.3\n<group> lovel=1 hivel=127\n<region> sample=a.wav lokey=c3 hikey=60 pitch_keycenter=60 loop_mode=loop_continuous loop_start=10 loop_end=500 cutoff=900\n#define $K 5\n")
    put("ableton", "a.als", gzip.compress(ALS.encode(), mtime=0)); put("ableton", "a.xml", ALS.encode())
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w") as z: z.writestr("project.xml", DAW); z.writestr("metadata.xml", "<MetaData/>")
    put("dawproject", "a.dawproject", b.getvalue())
    put("reaper", "a.rpp", RPP)
    for f in (NATIVE / "app/tests/data").glob("*.bwproject"): put("bitwig", f.name, f.read_bytes())

def run(exe, reader, work, secs):
    own = work / reader
    corpus = own / "corpus"; corpus.mkdir(parents=True, exist_ok=True)
    found = NATIVE / "fuzz/found" / reader
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0:allocator_may_return_null=1:max_allocation_size_mb=3000", UBSAN_OPTIONS="print_stacktrace=1", ASAN_SYMBOLIZER_PATH=shutil.which("llvm-symbolizer-20") or shutil.which("llvm-symbolizer") or "")
    if found.is_dir():
        for f in sorted(found.iterdir()):
            r = subprocess.run([exe, "-reader=" + reader, "-timeout=10", "-rss_limit_mb=2500", str(f)], env=env, capture_output=True, text=True, errors="replace")
            if r.returncode: return reader, False, "found/%s/%s breaks it again" % (reader, f.name), r.stderr
    r = subprocess.run([exe, "-reader=" + reader, "-max_total_time=%d" % secs, "-timeout=10", "-rss_limit_mb=2500", "-max_len=300000", "-seed=421",
                        "-print_final_stats=1", "-artifact_prefix=%s/" % own, str(corpus), str(work / "seeds" / reader)], env=env, capture_output=True, text=True, errors="replace")
    n = [l.split()[-1] for l in r.stderr.splitlines() if "number_of_executed_units" in l]
    if r.returncode == 0: return reader, True, "%s files" % (n[0] if n else "?"), ""
    return reader, False, "broken", r.stderr

def main():
    a = argparse.ArgumentParser(); a.add_argument("exe"); a.add_argument("work"); a.add_argument("--seconds", type=int, default=50)
    a.add_argument("--jobs", type=int, default=os.cpu_count()); a.add_argument("--only", default="")
    o = a.parse_args(); work = pathlib.Path(o.work).resolve(); exe = str(pathlib.Path(o.exe).resolve())
    seeds(work)
    readers = subprocess.run([exe, "-reader=list"], capture_output=True, text=True).stdout.split()
    if o.only: readers = [r for r in readers if r in o.only.split(",")]
    bad = 0
    with cf.ThreadPoolExecutor(o.jobs) as ex:
        for name, ok, what, log in ex.map(lambda r: run(exe, r, work, o.seconds), readers):
            print("%s %-10s %s" % ("ok  " if ok else "FAIL", name, what)); bad += not ok
            if not ok:
                keep = [l for l in log.splitlines() if "ERROR" in l or "runtime error" in l or re.match(r"\s+#\d+ 0x", l) or "SUMMARY" in l or "Test unit" in l]
                print("\n".join("      " + l[:220] for l in keep[:24]))
    print("%d failed" % bad); sys.exit(bool(bad))
main()
