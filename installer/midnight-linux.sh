#!/bin/bash
# Runs Midnight on Linux through Wine. Run it once: bash midnight-linux.sh setup, then bash midnight-linux.sh to start Midnight.
# Setup downloads Microsoft's GDI+ (through winetricks) into a Wine folder of its own, so text and icons come out smooth.
# Wine's built-in GDI+ draws them jagged. Microsoft's license doesn't let us ship it inside Midnight, which is why it is a step here.
set -e
here="$(cd "$(dirname "$0")" && pwd)"
export WINEPREFIX="${MIDNIGHT_WINEPREFIX:-$HOME/.midnight-wine}"
export WINEDEBUG=-all
# Ubuntu's "wine" is a 32-bit launcher: winetricks must be pointed at the 64-bit one that Midnight needs
if [ -x /usr/lib/wine/wine64 ]; then
    export WINE=/usr/lib/wine/wine64 WINE64=/usr/lib/wine/wine64
    export WINESERVER=/usr/lib/wine/wineserver64
    [ -x "$WINESERVER" ] || export WINESERVER=/usr/lib/wine/wineserver
fi
wine="${WINE:-wine}"
export PULSE_LATENCY_MSEC="${PULSE_LATENCY_MSEC:-100}"  # a bigger sound buffer: stops crackle and stutter on slower audio paths

need() { command -v "$1" >/dev/null || { echo "Missing '$1'. Install it with your package manager (for example: sudo apt install wine winetricks) and run this again."; exit 1; }; }
command -v "${WINE:-wine}" >/dev/null || need wine
cmd="${1:-run}"

if [ "$cmd" = setup ]; then
    need winetricks
    "$wine" wineboot -u >/dev/null 2>&1 || true
    mkdir -p "$WINEPREFIX/drive_c/windows/Fonts"
    cp "$here"/fonts/Figtree-*.ttf "$WINEPREFIX/drive_c/windows/Fonts/"
    winetricks -q gdiplus || true  # it can report a failure even when it worked, so the file is checked below
    "$wine" reg add 'HKCU\Software\Wine\DllOverrides' /v gdiplus /d native,builtin /f >/dev/null 2>&1  # winetricks can skip this step
    # WSL and most desktops have no ALSA card, only PulseAudio (or PipeWire's Pulse): without this Midnight finds no output.
    "$wine" reg add 'HKCU\Software\Wine\Drivers' /v Audio /d pulse /f >/dev/null 2>&1
    "${WINESERVER:-wineserver}" -k 2>/dev/null || true
    "$wine" wineboot -u >/dev/null 2>&1 || true  # Wine only lists the sound outputs again after this
    [ "$(stat -c %s "$WINEPREFIX/drive_c/windows/system32/gdiplus.dll")" -gt 1000000 ] || { echo "GDI+ did not install. Run: WINEPREFIX=$WINEPREFIX winetricks gdiplus"; exit 1; }
    echo "Done. Start Midnight with: bash $0"
    exit 0
fi

[ -d "$WINEPREFIX" ] || { echo "Run: bash $0 setup first."; exit 1; }
cd "$here"
exec "$wine" Midnight.exe "$@"
