"""Builds the two downloads: Midnight-Portable.zip and MidnightSetup.exe.

Build the app first (app\\build.bat). The engine DLL is built here, from the Rust repository (MIDNIGHT_ENGINE_REPO,
by default rust\\ here, or the repository next door). The FFmpeg archive named below sits in the deps folder
(MIDNIGHT_DEPS, by default ..\\midnight-share\\deps); Setup.exe also needs Inno Setup.

    python installer\\pack.py 1.1.0
"""
import getpass
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEPS = os.environ.get('MIDNIGHT_DEPS') or os.path.join(REPO, '..', 'midnight-share', 'deps')
OUT = os.environ.get('MIDNIGHT_OUT') or os.path.join(REPO, '..', 'midnight-share', 'release')
# the public repository carries the engine in rust\; here it is its own repository next door
ENGINE_REPO = os.environ.get('MIDNIGHT_ENGINE_REPO') or os.path.join(REPO, 'rust')
if not os.path.isdir(ENGINE_REPO):
    ENGINE_REPO = os.path.join(REPO, '..', '..', 'Rust-midnightdll-taste-engine')
FFMPEG = ('ffmpeg/ffmpeg-n8.1-latest-win64-lgpl-shared-8.1.zip', '05b4f963b704199dc156a5e901f2b67ece08b54555e9abe588d81f7b6ad0e536')


def archive(name, sha256):
    path = os.path.join(DEPS, name)
    with open(path, 'rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != sha256:
            sys.exit(f'{name} is not the expected file')
    return zipfile.ZipFile(path)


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


def build_engine():
    """Builds midnight_taste.dll with this PC's folders left out of it, and returns where it is."""
    target = os.path.join(ENGINE_REPO, 'target', 'pack')
    flags = ['-C', 'target-feature=+crt-static']
    for folder, name in ((os.path.expanduser('~'), 'home'), (os.path.abspath(ENGINE_REPO), 'engine')):
        flags += ['--remap-path-prefix', f'{folder}={name}']
    env = dict(os.environ, CARGO_ENCODED_RUSTFLAGS='\x1f'.join(flags), CARGO_TARGET_DIR=target)
    subprocess.run(['cargo', 'build', '--release', '--locked'], cwd=ENGINE_REPO, env=env, check=True)
    return os.path.join(target, 'release', 'midnight_taste.dll')


def rust_licences():
    """The licence texts of everything built into the engine DLL."""
    found = json.loads(subprocess.check_output(
        ['cargo', 'metadata', '--locked', '--format-version', '1', '--filter-platform', 'x86_64-pc-windows-msvc'],
        cwd=ENGINE_REPO))
    out = ['The parts built into midnight_taste.dll (SQLite, inside rusqlite, is in the public domain).\n']
    for package in sorted(found['packages'], key=lambda p: (p['name'], p['version'])):
        if package['source'] is None:
            continue  # the engine itself
        out.append(f"\n{'=' * 78}\n{package['name']} {package['version']}: {package['license']}\n{package['repository'] or ''}\n")
        folder = os.path.dirname(package['manifest_path'])
        for name in sorted(os.listdir(folder)):
            if name.upper().startswith(('LICENSE', 'LICENCE', 'COPYING', 'NOTICE')) and os.path.isfile(os.path.join(folder, name)):
                with open(os.path.join(folder, name), encoding='utf-8', errors='replace') as f:
                    out.append(f'\n--- {name}\n{f.read()}')
    return ''.join(out)


def stage(root):
    """The top holds Midnight.exe and the README; every DLL and program is in bin, every licence in licenses."""
    programs, licences = os.path.join(root, 'bin'), os.path.join(root, 'licenses')
    copy('app/build/Midnight.exe', root)
    copy('installer/README.txt', root)
    for name in ('bass.dll', 'basswasapi.dll', 'bassflac.dll', 'bassmix.dll', 'bassloud.dll'):
        copy(f'app/build/{name}', programs)
    for name in ('bass.txt', 'basswasapi.txt', 'bassflac.txt', 'bassmix.txt', 'bassloud.txt'):
        copy(f'vendor/bass/{name}', licences)
    copy('assets/icon/PHOSPHOR_LICENSE.txt', licences)
    copy('installer/THIRD-PARTY.txt', licences)
    for name in ('Figtree-Regular.ttf', 'Figtree-Bold.ttf', 'OFL.txt'):
        copy(f'app/fonts/{name}', os.path.join(root, 'fonts'))
    copy(build_engine(), programs)
    with open(os.path.join(licences, 'THIRD-PARTY-RUST.txt'), 'w', encoding='utf-8') as f:
        f.write(rust_licences())
    personal_check(root)  # our own files only: the third-party ones below are verified by their hash

    with archive(*FFMPEG) as z:
        for item in z.namelist():
            name = item.rsplit('/', 1)[-1]
            if name and name != 'ffplay.exe' and '/bin/' in item:
                with open(os.path.join(programs, name), 'wb') as f:
                    f.write(z.read(item))
            elif name == 'LICENSE.txt':
                with open(os.path.join(licences, 'FFmpeg-LICENSE.txt'), 'wb') as f:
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
