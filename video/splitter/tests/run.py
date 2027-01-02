# SPDX-License-Identifier: GPL-2.0-only
"""run.py mediatest folder: what media.c gives for each clip, then the clips damaged.

Each clip is two seconds of 64x48 at 25 pictures a second with a 440 Hz tone. The
damaged ones may fail to open or play short; the address checker must stay silent."""
import array, hashlib, os, random, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

tool, here = sys.argv[1:]
clips = os.path.join(here, 'clips')
WANT = {  # sound, rate, channels
    'aac.mp4': ('aac', 44100, 2), 'aac.mov': ('aac', 44100, 1), 'ac3.mkv': ('ac3', 44100, 2),
    'mp3.mkv': ('mp3', 44100, 1), 'vorbis.mkv': ('vorbis', 44100, 2), 'flac.mkv': ('flac', 8000, 1)}
bad = []


def run(clip, out, *more):
    v, s = os.path.join(out, 'v'), os.path.join(out, 's')
    r = subprocess.run([tool, clip, v, s, *more], capture_output=True, text=True, errors='replace', timeout=20)
    return r, v, s


def check(ok, what):
    if not ok:
        bad.append(what)
        print('FAIL', what)


def tone(path, rate, channels):
    """zero crossings of the first channel, as a frequency"""
    a = array.array('h', open(path, 'rb').read())[::channels]
    a = a[len(a) // 4:len(a) * 3 // 4]
    return sum((x < 0) != (y < 0) for x, y in zip(a, a[1:])) / 2 / (len(a) / rate), max(map(abs, a))


def whole(name):
    sound, rate, ch = WANT[name]
    with tempfile.TemporaryDirectory() as d:
        r, v, s = run(os.path.join(clips, name), d)
        o = r.stdout
        check(r.returncode == 0, f'{name}: {o} {r.stderr[:2000]}')
        check(o.startswith('64x48 nal 4 ') and f', {sound} {rate} Hz {ch} ch, 2.' in o and ' 50 pictures ' in o, f'{name}: {o}')
        n = os.path.getsize(s) / (2 * ch * rate)
        f, loud = tone(s, rate, ch)
        check(1.95 < n < 2.15 and 435 < f < 445 and loud > 1000, f'{name}: {n:.3f} s of sound, {f:.1f} Hz, peak {loud}')
        pics = open(v, 'rb').read()
        # every picture as a start code and a unit of type 1 or 5
        units = [pics[i + 4] & 31 for i in range(len(pics) - 4) if pics[i:i + 4] == b'\0\0\0\1']
        check(units.count(5) == 2 and units.count(1) == 48 and 7 in units and 8 in units, f'{name}: units {units[:12]}')
        r, v, s = run(os.path.join(clips, name), d, '1500')      # the second key picture is at 1 s
        check(r.returncode == 0 and ' 25 pictures ' in r.stdout and 'SEEK' not in r.stdout, f'{name} from 1.5 s: {r.stdout}{r.stderr[:500]}')
        return hashlib.sha256(pics).hexdigest()


def damaged(job):
    name, seed = job
    rnd = random.Random(f'{name} {seed}')
    b = bytearray(open(os.path.join(clips, name), 'rb').read())
    if seed % 4 == 0:
        del b[rnd.randrange(1, len(b)):]
    for _ in range(rnd.choice((1, 4, 30))):
        # the tables at the start and the end matter most
        at = rnd.choice((rnd.randrange(len(b)), rnd.randrange(min(len(b), 1500)), len(b) - 1 - rnd.randrange(min(len(b), 3000))))
        b[at] = rnd.choice((0, 255, 127, 128, rnd.randrange(256)))
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, 'clip')
        open(p, 'wb').write(b)
        try:
            r, _, _ = run(p, d, *(['700'] if seed % 3 == 0 else []))
        except subprocess.TimeoutExpired:
            check(False, f'{name} damaged {seed}: hangs')
            return
        check(r.returncode in (0, 1) and not ('Sanitizer' in r.stderr or 'runtime error' in r.stderr),
              f'{name} damaged {seed}: {r.returncode} {r.stderr[:1500]}')


count = int(os.environ.get('SPLITTER_DAMAGED', '60'))
with ThreadPoolExecutor(os.cpu_count()) as pool:
    same = dict(zip(WANT, pool.map(whole, WANT)))
    list(pool.map(damaged, [(n, s) for n in WANT for s in range(count)]))
if bad:
    sys.exit(f'{len(bad)} splitter tests failed')
print(f'splitter tests: ok ({len(WANT)} files, {len(WANT) * count} damaged ones)')
