"""Builds the two downloads: Midnight-Portable.zip and MidnightSetup.exe.

Build the app first (app\\build.bat). The Python and FFmpeg archives named below sit in the deps folder
(MIDNIGHT_DEPS, by default ..\\midnight-share\\deps); Setup.exe also needs Inno Setup.

    python installer\\pack.py 1.1.0
"""
import getpass
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEPS = os.environ.get('MIDNIGHT_DEPS') or os.path.join(REPO, '..', 'midnight-share', 'deps')
OUT = os.environ.get('MIDNIGHT_OUT') or os.path.join(REPO, '..', 'midnight-share', 'release')
PYTHON = ('python/python-3.13.17-embed-amd64.zip', '9e35319bffedab8b36ad44d8f377cb4f1733bcec257a0b6d04d94f01486ddb38')
FFMPEG = ('ffmpeg/ffmpeg-n8.1-latest-win64-lgpl-shared-8.1.zip', '05b4f963b704199dc156a5e901f2b67ece08b54555e9abe588d81f7b6ad0e536')


def archive(name, sha256):
    path = os.path.join(DEPS, name)
    with open(path, 'rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != sha256:
            sys.exit(f'{name} is not the expected file')
    return zipfile.ZipFile(path)


def tracked(repo, folder):
    # -z: names with spaces or accents come back as they are, not quoted
    out = subprocess.check_output(['git', '-C', repo, 'ls-files', '-z', folder])
    return [name for name in out.decode('utf-8').split('\0') if name]


def shipped(name):
    """False for the tests, the stress tests and developer tools: they stay home."""
    return not (name.startswith(('test_', 'stress_')) or name.endswith(('.wav', '_server.py'))
                or name in ('voice_lab.py', 'voice_base.py', 'evaluate_taste.py'))


def inno_compiler():
    inno = [os.path.join(os.environ.get(v, ''), 'Inno Setup 7', 'ISCC.exe') for v in ('ProgramFiles', 'ProgramFiles(x86)')]
    inno += [os.path.join(os.environ.get('LOCALAPPDATA', ''), 'Programs', 'Inno Setup 7', 'ISCC.exe')]
    compiler = next((p for p in inno if os.path.isfile(p)), None)
    if not compiler:
        sys.exit('Inno Setup is not installed: MidnightSetup.exe was not built')
    return compiler


def copy(source, folder):
    os.makedirs(folder, exist_ok=True)
    shutil.copy(os.path.join(REPO, source), folder)


# Python packages the engine imports, copied from the deps folder (deps\\site-packages, with their licence files in _licenses).
# pykakasi is GPL-3.0-or-later: its licence text ships with it and THIRD-PARTY.txt says so.
SITE_PACKAGES = ('pykakasi', 'jaconv', 'deprecated', 'wrapt', 'anyascii', '_licenses')


def add_site_packages(root, deps=None):
    source = os.path.join(deps or DEPS, 'site-packages')
    for name in SITE_PACKAGES:
        if not os.path.isdir(os.path.join(source, name)):
            sys.exit(f'{name} is missing from {source}: the DJ could not read Japanese names')
    target = os.path.join(root, 'python', 'site-packages')
    for name in SITE_PACKAGES:
        shutil.copytree(os.path.join(source, name), os.path.join(target, name), ignore=shutil.ignore_patterns('__pycache__', '*.pyc'))
    with open(os.path.join(root, 'python', 'python313._pth'), 'a', encoding='ascii') as f:
        f.write('site-packages\n')


def stage(root):
    for name in ('Midnight.exe', 'bass.dll', 'basswasapi.dll', 'bassflac.dll', 'bassmix.dll', 'bassloud.dll'):
        copy(f'app/build/{name}', root)
    for name in ('bass.txt', 'basswasapi.txt', 'bassflac.txt', 'bassmix.txt', 'bassloud.txt'):
        copy(f'vendor/bass/{name}', root)
    copy('assets/icon/PHOSPHOR_LICENSE.txt', root)
    for name in ('Figtree-Regular.ttf', 'Figtree-Bold.ttf', 'OFL.txt'):
        copy(f'app/fonts/{name}', os.path.join(root, 'fonts'))
    for name in ('README.txt', 'THIRD-PARTY.txt'):
        copy(f'installer/{name}', root)
    for rel in tracked(REPO, 'engine'):
        name = os.path.basename(rel)
        if shipped(name):
            copy(rel, os.path.join(root, os.path.dirname(rel)))
    personal_check(root)  # our own files only: the third-party ones below are verified by their hash

    with archive(*PYTHON) as z:
        z.extractall(os.path.join(root, 'python'))
    with open(os.path.join(root, 'python', 'python313._pth'), 'a', encoding='ascii') as f:
        f.write('..\\engine\n')  # the embeddable Python only imports from the places listed here
    add_site_packages(root)
    with archive(*FFMPEG) as z:
        os.makedirs(os.path.join(root, 'ffmpeg'))
        for item in z.namelist():
            name = item.rsplit('/', 1)[-1]
            if name and name != 'ffplay.exe' and ('/bin/' in item or name == 'LICENSE.txt'):
                with open(os.path.join(root, 'ffmpeg', name), 'wb') as f:
                    f.write(z.read(item))


def personal_check(root):
    """Nothing of the PC that packs it, or of its owner, may travel with the download."""
    email = subprocess.run(['git', '-C', REPO, 'config', 'user.email'], capture_output=True, text=True).stdout.strip()
    real_email = '' if email.endswith('@localhost') else email  # a placeholder address says nothing about its owner
    needles = {n for n in (getpass.getuser(), real_email, real_email.split('@')[0]) if len(n) > 3}
    for folder, _, files in os.walk(root):
        for name in files:
            with open(os.path.join(folder, name), 'rb') as f:
                data = f.read().lower()
            if any(n.lower().encode() in data or n.lower().encode('utf-16le') in data for n in needles):
                sys.exit(f'{name} holds a personal name or address: not packed')


def main(version):
    os.makedirs(OUT, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        root = os.path.join(tmp, 'Midnight')
        stage(root)
        portable = os.path.join(OUT, 'Midnight-Portable.zip')
        with zipfile.ZipFile(portable, 'w', zipfile.ZIP_DEFLATED) as z:
            for folder, _, files in os.walk(root):
                for name in files:
                    full = os.path.join(folder, name)
                    z.write(full, os.path.relpath(full, tmp))
            with open(os.path.join(REPO, 'installer', 'midnight-linux.sh'), 'rb') as f:  # Linux (Wine) helper: zip only
                z.writestr('Midnight/midnight-linux.sh', f.read().replace(b'\r\n', b'\n'))  # bash chokes on Windows line ends
            z.writestr('Midnight/portable.txt', 'Midnight keeps everything it saves in the data folder beside this file.\n')
        print(portable, os.path.getsize(portable) // 1000000, 'MB')

        subprocess.run([inno_compiler(), '/Q', f'/DStage={root}', f'/DAppVersion={version}', f'/DOutDir={os.path.abspath(OUT)}',
                        os.path.join(REPO, 'installer', 'midnight.iss')], check=True)
        print(os.path.join(os.path.abspath(OUT), 'MidnightSetup.exe'))


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else '1.1.0')
