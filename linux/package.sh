#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
if [[ ! -f linux/bass/bassmix.h || ! -f linux/bass/libbassmix.so || ! -f linux/bass/bassmix.txt ]]; then
    echo 'Missing BASSmix. Copy bassmix.h, x86_64/libbassmix.so and bassmix.txt from https://www.un4seen.com/files/bassmix24-linux.zip into linux/bass/.' >&2
    exit 1
fi

version=${1:-1.0.3}
arch=$(dpkg --print-architecture)
dist=linux/dist
deb="$dist/midnight_${version}_${arch}.deb"

bash linux/build.sh

stage=$(mktemp -d /tmp/midnight-pkg.XXXXXX)
chmod 0755 "$stage"
shlib_dir=$(mktemp -d /tmp/midnight-shlibs.XXXXXX)
cleanup() {
    rm -rf "$stage" "$shlib_dir"
}
trap cleanup EXIT

install -d -m 0755 \
    "$stage/DEBIAN" \
    "$stage/usr/bin" \
    "$stage/usr/lib/midnight" \
    "$stage/usr/share/midnight" \
    "$stage/usr/share/midnight/fonts" \
    "$stage/usr/share/applications" \
    "$stage/usr/share/icons/hicolor/512x512/apps" \
    "$stage/usr/share/doc/midnight" \
    "$stage/usr/share/man/man1"

install -m 0755 linux/out/midnight "$stage/usr/bin/midnight"
strip --strip-unneeded "$stage/usr/bin/midnight"
install -m 0644 linux/out/libmidnight_taste.so "$stage/usr/lib/midnight/"
notices="$stage/usr/share/doc/midnight/THIRD-PARTY-RUST.txt"
python3 -IB - > "$notices" <<'PYTHON'
import json
from pathlib import Path
import subprocess

found = json.loads(subprocess.check_output(
    ['cargo', 'metadata', '--locked', '--format-version', '1', '--filter-platform', 'x86_64-unknown-linux-gnu'],
    cwd='rust'))
print('The parts built into libmidnight_taste.so (SQLite, inside rusqlite, is in the public domain).')
for package in sorted(found['packages'], key=lambda p: (p['name'], p['version'])):
    if package['source'] is None:
        continue
    print(f"\n{'=' * 78}\n{package['name']} {package['version']}: {package['license']}\n{package['repository'] or ''}")
    for path in sorted(Path(package['manifest_path']).parent.iterdir()):
        if path.name.upper().startswith(('LICENSE', 'LICENCE', 'COPYING', 'NOTICE')) and path.is_file():
            print(f"\n--- {path.name}\n{path.read_text(encoding='utf-8', errors='replace')}")
PYTHON
grep -q '^rusqlite ' "$notices"
grep -q '^--- LICENSE' "$notices"
# BASS is closed source: shipped as it is, not stripped
install -m 0644 linux/out/libbass*.so "$stage/usr/lib/midnight/"
install -m 0644 linux/bass/bass.txt "$stage/usr/share/doc/midnight/bass.txt"
install -m 0644 linux/bass/bassmix.txt "$stage/usr/share/doc/midnight/bassmix.txt"

for src in engine/*.py; do
    name=${src##*/}
    case "$name" in
        test_*.py|stress_*.py|*_server.py|voice_lab.py|voice_base.py|evaluate_taste.py)
            continue
            ;;
    esac
    install -m 0644 "$src" "$stage/usr/share/midnight/$name"
done
install -m 0644 engine/djlines_bank.json engine/djlines_punct.json engine/pronounce.json \
    "$stage/usr/share/midnight/"

MIDNIGHT_DIR="$shlib_dir" /usr/bin/python3 -IB - "$stage/usr/share/midnight" <<'PYTHON'
import importlib
from pathlib import Path
import sys

engine = Path(sys.argv[1])
sys.path.insert(0, str(engine))
modules = sorted(engine.glob("*.py"))
for path in modules:
    module = importlib.import_module(path.stem)
    if Path(module.__file__) != path:
        sys.exit(f"Wrong module loaded for {path.name}")
print(f"PASS imported {len(modules)} staged engine modules")
PYTHON

install -m 0644 \
    app/fonts/Figtree-Regular.ttf \
    app/fonts/Figtree-Bold.ttf \
    app/fonts/OFL.txt \
    "$stage/usr/share/midnight/fonts/"

install -m 0644 assets/icon/midnight-linux-512.png \
    "$stage/usr/share/icons/hicolor/512x512/apps/midnight.png"

cat > "$stage/usr/share/applications/midnight.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Midnight
GenericName=Music Player
Comment=Desktop music player for your local library
Exec=midnight
Icon=midnight
Terminal=false
Categories=AudioVideo;Audio;Player;
Keywords=music;audio;player;library;
StartupWMClass=midnight
EOF
chmod 0644 "$stage/usr/share/applications/midnight.desktop"

cat > "$stage/usr/share/doc/midnight/copyright" <<'EOF'
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: Midnight

Files: *
Copyright: 2026 Midnight Authors
License: Expat

Files: usr/share/icons/hicolor/512x512/apps/midnight.png
Copyright: 2023 Phosphor Icons
           2026 Midnight Authors
License: Expat

Files: usr/share/midnight/fonts/*
Copyright: 2022 The Figtree Project Authors (https://github.com/erikdkennedy/figtree)
License: SIL-OFL-1.1
EOF
sed 's/^$/./; s/^/ /' app/fonts/OFL.txt >> "$stage/usr/share/doc/midnight/copyright"
cat >> "$stage/usr/share/doc/midnight/copyright" <<'EOF'

Files: usr/bin/midnight
Copyright: 2026 Midnight Authors
License: Expat
Comment: Dynamically links Qt 6 libraries (Qt6Core, Qt6Gui, Qt6Widgets,
 Qt6Multimedia, Qt6DBus) provided by the system under the GNU LGPL v3
 (/usr/share/common-licenses/LGPL-3), plays sound through the BASS library (see below), and uses system
 Python 3 and FFmpeg at runtime.

Files: usr/lib/midnight/libmidnight_taste.so
Copyright: 2026 Midnight Authors
License: Expat
Comment: See THIRD-PARTY-RUST.txt for the bundled crates and their licences.

Files: usr/lib/midnight/libbass*.so
Copyright: Un4seen Developments Ltd
License: BASS
Comment: BASS audio library and BASSmix, https://www.un4seen.com. Free for non-commercial
 use; commercial use needs a licence from Un4seen. See bass.txt and bassmix.txt in this folder.

License: Expat
 Permission is hereby granted, free of charge, to any person obtaining a copy
 of this software and associated documentation files (the "Software"), to deal
 in the Software without restriction, including without limitation the rights
 to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:
 .
 The above copyright notice and this permission notice shall be included in all
 copies or substantial portions of the Software.
 .
 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 SOFTWARE.
EOF
chmod 0644 "$stage/usr/share/doc/midnight/copyright"

cat <<EOF | gzip -n -9 > "$stage/usr/share/doc/midnight/changelog.gz"
midnight (${version}) unstable; urgency=low

  * Build the 1.0 desktop player for Ubuntu 24.04.

 -- Midnight <packaging@midnight.invalid>  $(date -R -u)
EOF
chmod 0644 "$stage/usr/share/doc/midnight/changelog.gz"

cat <<'EOF' | gzip -n -9 > "$stage/usr/share/man/man1/midnight.1.gz"
.TH MIDNIGHT 1 "2026-12-08" "Midnight" "User Commands"
.SH NAME
midnight \- nocturnal desktop music player
.SH SYNOPSIS
.B midnight
[\fIOPTION\fR]
.SH DESCRIPTION
Midnight is a desktop music player for local audio libraries with playlists,
mixes, lyrics display, and audio visualization.
.SH OPTIONS
.TP
.B \-\-silent
Start with audio output muted.
.TP
.B \-\-make-sample \fIDIR\fR
Generate a sample music library in an empty directory \fIDIR\fR.
.TP
.B \-\-test-library
Verify loading a generated sample library.
.TP
.B \-\-test-host
Run the host integration self-test against a temporary sample library.
.TP
.B \-\-test-click
Run the offscreen UI click and visualizer self-test.
.TP
.B \-\-test-audio [\fIFILE\fR]
Run the audio playback and spectrum self-test.
.TP
.B \-\-fixture [\fIOUTPUT.png\fR]
Render or launch the showcase fixture window.
.SH ENVIRONMENT
.TP
.B MIDNIGHT_DATA
Override the data directory (defaults to \fI$XDG_DATA_HOME/Midnight\fR or \fI~/.local/share/Midnight\fR).
EOF
chmod 0644 "$stage/usr/share/man/man1/midnight.1.gz"

mkdir -p "$shlib_dir/debian"
cat > "$shlib_dir/debian/control" <<'EOF'
Source: midnight
Section: sound
Priority: optional
Maintainer: Midnight <packaging@midnight.invalid>

Package: midnight
Architecture: any
Description: Midnight music player
EOF
shlibs_out=$(cd "$shlib_dir" && dpkg-shlibdeps -O --ignore-missing-info -l"$stage/usr/lib/midnight" \
    -e"$stage/usr/bin/midnight" -e"$stage/usr/lib/midnight/libmidnight_taste.so")
shlibs_depends=${shlibs_out#shlibs:Depends=}
test -n "$shlibs_depends"

runtime_depends="gstreamer1.0-plugins-base, gstreamer1.0-plugins-good, gstreamer1.0-pulseaudio, gstreamer1.0-alsa, gstreamer1.0-libav, python3, ffmpeg, pulseaudio-utils"
installed_size=$(du -sk --exclude="$stage/DEBIAN" "$stage" | awk '{print $1}')

cat > "$stage/DEBIAN/control" <<EOF
Package: midnight
Version: ${version}
Section: sound
Priority: optional
Architecture: ${arch}
Installed-Size: ${installed_size}
Maintainer: Midnight <packaging@midnight.invalid>
Depends: ${shlibs_depends}, ${runtime_depends}
Recommends: libasound2-plugins | pipewire-alsa
Description: Nocturnal desktop music player
 Midnight is a desktop music player for local audio libraries featuring
 library scanning, curated mixes, playlists, lyrics, and audio visualization.
EOF
chmod 0644 "$stage/DEBIAN/control"

cat > "$stage/DEBIAN/prerm" <<'EOF'
#!/bin/sh
set -e
case "$1" in
    remove|upgrade|deconfigure)
        rm -rf /usr/share/midnight/__pycache__
        ;;
esac
EOF
chmod 0755 "$stage/DEBIAN/prerm"

mkdir -p "$dist"
dpkg-deb --root-owner-group --build "$stage" "$deb"
chmod 0644 "$deb"
printf 'Built %s (%s bytes)\n' "$deb" "$(wc -c < "$deb")"
