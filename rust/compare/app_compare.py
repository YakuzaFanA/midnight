"""Every job the desktop app starts, run by the Python scripts and by the DLL's mt_app on copies of one data folder,
with online lookups off:

    python app_compare.py [data folder]

Without a data folder a small made-up library is used."""
import ctypes
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
DLL = os.path.join(HERE, '..', 'target', 'release', 'midnight_taste.dll')
ENGINE = os.environ.get('MIDNIGHT_ENGINE') or os.path.join(HERE, '..', '..', 'Midnight-preAlpha', 'aimp-spotify-wt-audio', 'engine')


def run_dll(args):
    """The child: what Midnight's thread does, on this process's own pipes."""
    import msvcrt

    app = ctypes.CDLL(DLL).mt_app
    app.argtypes = [ctypes.c_char_p, ctypes.c_void_p, ctypes.c_void_p]
    code = app('\n'.join(args).encode('utf-8'), msvcrt.get_osfhandle(0), msvcrt.get_osfhandle(1))
    os._exit(code)


if len(sys.argv) > 1 and sys.argv[1] == '--run':
    run_dll(sys.argv[2:])

failed = []


def check(name, ok, detail=''):
    print('PASS' if ok else 'FAIL', name, '' if ok else detail)
    if not ok:
        failed.append(name)


work = tempfile.mkdtemp(prefix='midnight-app-')
data = sys.argv[1] if len(sys.argv) > 1 else None
sides = {}
for side in ('python', 'rust'):
    folder = os.path.join(work, side)
    if data:
        shutil.copytree(data, folder, ignore=shutil.ignore_patterns('art', 'dj-cache', '*cache*', '*.lock', 'engine.log'))
    else:
        os.makedirs(folder)
        music = os.path.join(work, 'music')
        os.makedirs(music, exist_ok=True)
        for name in ('Casiopea - Asayake', 'Prep - Cheapest Flight', '山下達郎 - Sparkle'):
            with open(os.path.join(music, name + '.mp3'), 'wb') as f:
                f.write(b'\xff\xfb\x90\x00' * 4000)
            with open(os.path.join(music, name + '.lrc'), 'w', encoding='utf-8') as f:
                f.write('[00:01.00]line\n')
        with open(os.path.join(folder, 'music_dirs.txt'), 'w', encoding='utf-8') as f:
            f.write(music + '\n')
        with open(os.path.join(folder, 'plays.jsonl'), 'w', encoding='utf-8') as f:
            for i in range(12):
                name = ('Casiopea - Asayake', '山下達郎 - Sparkle')[i % 2]
                artist, title = name.split(' - ')
                f.write(json.dumps({'at': 1797000000 + i * 3600, 'path': os.path.join(music, name + '.mp3'), 'title': title,
                                    'artist': artist, 'album': '', 'genre': 'Jazz  Fusion', 'bpm': 0, 'duration': 240,
                                    'listened': 240}, ensure_ascii=False) + '\n')
    open(os.path.join(folder, 'no_online'), 'w').close()
    sides[side] = folder


def env(side):
    out = dict(os.environ, MIDNIGHT_DIR=sides[side], PYTHONIOENCODING='utf-8')
    out.pop('ANTHROPIC_API_KEY', None)
    return out


def run(side, *args, text=None):
    command = ([sys.executable, '-B', os.path.join(ENGINE, args[0]), *args[1:]] if side == 'python'
               else [sys.executable, os.path.abspath(__file__), '--run', *args])
    done = subprocess.run(command, cwd=ENGINE, env=env(side), capture_output=True, timeout=600,
                          input=None if text is None else text.encode('utf-8'))
    out = done.stdout.decode('utf-8', 'replace').replace('\r\n', '\n').replace(sides[side], 'DATA')
    return done.returncode, out, done.stderr.decode('utf-8', 'replace')[-500:]


def same(name, *args, text=None):
    p = run('python', *[a.replace('{data}', sides['python']) for a in args], text=text)
    r = run('rust', *[a.replace('{data}', sides['rust']) for a in args], text=text)
    read = (lambda o: json.loads(o) if o.startswith('{') else o)  # the app reads the fields, not their order
    check(name, (p[0], read(p[1])) == (r[0], read(r[1])), f'python {p!r:.700}\n  rust {r!r:.700}')
    return r


def home(side):
    """home.tsv list by list, as sync_compare.py reads it: the browse mixes are picked anew on every export."""
    with open(os.path.join(sides[side], 'home.tsv'), encoding='utf-8') as f:
        blocks = f.read().replace(sides[side], 'DATA').split('\nP\t')
    out = []
    for block in blocks:
        head, *rows = block.splitlines()
        out.append((head, len(rows) if head.endswith('\tbrowse') else rows))
    return out


p, r = run('python', 'sync.py'), run('rust', 'sync.py')
check('sync runs', p[0] == 0 and r[0] == 0, (p, r))
a, b = home('python'), home('rust')
check('sync writes the same home.tsv', a == b and len(a) > 1,
      f'{len(a)} vs {len(b)} lists: {next(((x[0], y[0]) for x, y in zip(a, b) if x != y), None)}')

for period in ('week', 'month', 'year', 'all'):
    same(f'stats {period}', 'stats.py', '--period', period, '--tsv')
for args in (['--status'], ['--set-enabled', 'off'], ['--set-enabled', 'on'], ['--flush'], ['--disconnect'],
             ['--listen', 'x.mp3', '--played', '200', '--at', '1797000000']):
    same(f'scrobble {" ".join(args[:2])}', 'scrobble.py', *args, '--data-dir', '{data}')
same('scrobble login offline', 'scrobble.py', '--listenbrainz-login', '--stdin', '--data-dir', '{data}', text='nonsense\n')

with open(os.path.join(sides['rust'], 'home.tsv'), encoding='utf-8') as f:
    cells = f.read().replace('\n', '\t').split('\t')
song = next((c for c in cells if c.lower().endswith(('.mp3', '.flac', '.m4a'))), None)
check('a song to ask lyrics for', song, 'none in home.tsv')
if song:
    same('lyrics for a song', 'lyrics.py', '--song', song)

phone = subprocess.Popen([sys.executable, os.path.abspath(__file__), '--run', 'phone_sync.py'], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env('rust'))
line = phone.stdout.readline().decode()
check('phone sync is ready with a code', line.startswith('ready\t') and len(line.split('\t')[1].strip()) >= 10, repr(line))
try:
    rest, errors = phone.communicate(timeout=30)  # closes stdin, as Midnight does
    check('phone sync stops when the app closes the pipe', phone.returncode == 0 and b'done' not in rest, (rest, errors))
except subprocess.TimeoutExpired:
    phone.kill()
    check('phone sync stops when the app closes the pipe', False, 'still running')

r = run('rust', 'stats.py', '--period', 'never', '--tsv')
check('a failing job says so and exits 1', r[0] == 1 and r[1].startswith('Midnight:'), r)
with open(os.path.join(sides['rust'], 'engine.log'), encoding='utf-8') as f:
    log = f.read()
check('every job is in engine.log', all(s in log for s in ('sync_all ok', 'stats ok', 'scrobble', 'phone start ok', 'FAILED')), log)

shutil.rmtree(work, ignore_errors=True)
print('FAILED' if failed else 'ALL OK', *failed)
sys.exit(bool(failed))
