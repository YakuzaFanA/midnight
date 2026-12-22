#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
if [[ ! -f linux/bass/bassmix.h || ! -f linux/bass/libbassmix.so || ! -f linux/bass/bassmix.txt ]]; then
    echo 'Missing BASSmix. Copy bassmix.h, x86_64/libbassmix.so and bassmix.txt from https://www.un4seen.com/files/bassmix24-linux.zip into linux/bass/.' >&2
    exit 1
fi

out=linux/out
sdk=${AIMP_SDK_CPP:-vendor/aimp-sdk/Sources/Cpp}
if [[ ! -f "$sdk/apiCore.h" ]]; then
    printf 'AIMP SDK headers missing. Set AIMP_SDK_CPP to the Windows build SDK Sources/Cpp directory.\n' >&2
    exit 1
fi
[[ $(uname -m) == x86_64 ]] || { echo 'The BASS libraries in linux/bass are for x86_64 only.' >&2; exit 1; }
for need in bass.h libbass.so libbassflac.so libbassopus.so libbass_aac.so libbasswv.so libbassape.so libbassalac.so; do
    if [[ ! -f "linux/bass/$need" ]]; then
        printf 'linux/bass/%s is missing. Download bass24-linux.zip and the flac, opus, aac, wv, ape and alac add-ons from https://www.un4seen.com and copy bass.h and the x86_64 .so files into linux/bass/.\n' "$need" >&2
        exit 1
    fi
done
mkdir -p "$out/fonts"
cp app/fonts/Figtree-{Regular,Bold}.ttf app/fonts/OFL.txt "$out/fonts/"

(
    cd rust
    export CARGO_TARGET_DIR="$PWD/target"
    export RUSTFLAGS="${RUSTFLAGS:-} --remap-path-prefix=$PWD=. --remap-path-prefix=${CARGO_HOME:-$HOME/.cargo}=cargo --remap-path-prefix=$HOME=home"
    export CFLAGS="${CFLAGS:-} -ffile-prefix-map=${CARGO_HOME:-$HOME/.cargo}=cargo -ffile-prefix-map=$PWD=."
    cargo build --locked --release
    so=../linux/out/libmidnight_taste.so
    strip --strip-unneeded -o "$so" target/release/libmidnight_taste.so
    if LC_ALL=C grep -aFq -e "${PWD%/rust}" -e "$HOME/" -e "${CARGO_HOME:-$HOME/.cargo}/" -e '/mnt/' -e '/home/' "$so"; then
        echo 'Local path in libmidnight_taste.so' >&2
        exit 1
    fi
    nm -D --defined-only "$so" | grep ' T mt_app$'
)

# shortcut: borrow the Windows showcase setup until the fixture has a shared header.
awk '
    /std::wstring suitDir =/ { in_fixture = 1 }
    /\/\/ 1\. Ember-role pixel audit/ { in_fixture = 0; audit = 1 }
    audit && /sv\.SetNowPlaying\(\{suiteTrackB/ { print; getline; print; exit }
    in_fixture { print }
' plugin/test_ui.cpp | sed '
    s/\r$//
    s@L"\\\\@L"/@g
    s@CreateDirectoryW(suitDir.c_str(), nullptr);@if (!QDir().mkdir(QString::fromStdWString(suitDir))) return false;@
    s@std::ofstream f(suiteLrcPath,@std::ofstream f(Utf8(suiteLrcPath),@
    s@    View sv;@@
' > "$out/home_fixture.inc"

# Apply platform changes to copies so Windows and Linux build from the same sources.
mapfile -t ui < <(grep -oE '%~dp0ui_[[:alnum:]_]+\.cpp' plugin/ui_sources.bat | cut -c6-)
((${#ui[@]}))
sources=("${ui[@]}" album_names.cpp ui_files.cpp ui_host.cpp plugin.cpp discord_presence.cpp)
for src in "${sources[@]}" ui_view.h ui_host.h host_api.h ui_internal.h ui_painter.h ui_icons.h launch.h; do
    sed 's/\r$//' "plugin/$src" > "$out/$src"
done
for src in player.cpp main.cpp loudness.h; do
    sed 's/\r$//' "app/$src" > "$out/$src"
done
for changes in linux/*.patch; do
    patch -d "$out" -p2 --batch --forward --fuzz=0 -s < "$changes"
done

read -ra flags <<< "$(pkg-config --cflags Qt6Widgets Qt6Multimedia Qt6DBus)"
read -ra libs <<< "$(pkg-config --libs Qt6Widgets Qt6Multimedia Qt6DBus)"
"$(pkg-config --variable=libexecdir Qt6Core)/moc" -i linux/media.inc -o "$out/media.moc"
files=(linux/{home,audio,bassio,library,win_window,win_process}.cpp "${sources[@]/#/$out/}" "$out"/{player,main}.cpp)
printf '%s\n' "${files[@]}" | xargs -P "$(nproc)" -I{} sh -c '
    src=$1; shift
    exec c++ "$@" -c "$src" -o "linux/out/${src##*/}.o"
' sh {} -std=c++20 -O1 -fPIC -pthread -DQT_NO_KEYWORDS -DUNICODE -D_UNICODE \
    -I"$out" -Ilinux -Ilinux/bass -Iapp -Iplugin -I"$sdk" "${flags[@]}"
objects=("${files[@]##*/}")
objects=("${objects[@]/#/$out/}")
c++ -pthread "${objects[@]/%/.o}" -o "$out/midnight" "${libs[@]}" -Llinux/bass -lbass -lbassmix \
    -Wl,-rpath,'$ORIGIN' -Wl,-rpath,/usr/lib/midnight
cp linux/bass/libbass*.so "$out/"
