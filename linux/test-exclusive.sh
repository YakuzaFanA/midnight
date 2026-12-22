#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
out=linux/out
MIDNIGHT_DIR=$(mktemp -d)
export MIDNIGHT_DIR
export MIDNIGHT_DATA="$MIDNIGHT_DIR"
# Only substitute device discovery and negotiation. BASS still decodes, mixes and plays on its no-sound device.
c++ -std=c++20 -Ilinux/bass -x c++ -c -o "$out/test-output.o" - <<'CPP'
#include "bass.h"
#include <cstdlib>
#include <cstring>

static bool direct;
static DWORD requested;
static bool scenario(const char* name) { return !strcmp(getenv("OUTPUT_TEST"), name); }

extern "C" {
BOOL __real_BASS_Init(int, DWORD, DWORD, void*, void*);
BOOL __wrap_BASS_Init(int index, DWORD rate, DWORD flags, void*, void*)
{
    direct = index == 2 && !(flags & BASS_DEVICE_DMIX);
    requested = rate;
    if (direct && (scenario("busy") || (scenario("one-rate-refused") && rate == 48000)))
        return FALSE;
    return __real_BASS_Init(0, rate, 0, nullptr, nullptr);
}

BOOL __wrap_BASS_GetDeviceInfo(DWORD index, BASS_DEVICEINFO* info)
{
    if (index == 1)
        *info = {"Desktop", "default", BASS_DEVICE_ENABLED | BASS_DEVICE_DEFAULT};
    else if (index == 2)
        *info = {"Test DAC", "hw:0,0", BASS_DEVICE_ENABLED};
    else
        return FALSE;
    return TRUE;
}

BOOL __wrap_BASS_GetInfo(BASS_INFO* info)
{
    *info = {};
    info->speakers = scenario("mono") ? 1 : 2;
    info->freq = scenario("wrong-rate") ? 32000 : requested;
    if (scenario("dmix"))
        info->initflags = BASS_DEVICE_DMIX;
    return TRUE;
}

BOOL __real_BASS_ChannelPlay(DWORD, BOOL);
BOOL __wrap_BASS_ChannelPlay(DWORD channel, BOOL restart)
{
    return !(direct && scenario("start-fails")) && __real_BASS_ChannelPlay(channel, restart);
}
}
CPP
read -ra flags <<< "$(pkg-config --cflags --libs Qt6Widgets Qt6Multimedia)"
c++ -std=c++20 -fPIC -DQT_NO_KEYWORDS -Ilinux -Iapp linux/test_exclusive.cpp "$out"/{audio.cpp,bassio.cpp,test-output}.o \
    "${flags[@]}" -Llinux/bass -lbass -lbassmix -Wl,-rpath,'$ORIGIN' \
    -Wl,--wrap=BASS_Init,--wrap=BASS_GetDeviceInfo,--wrap=BASS_GetInfo,--wrap=BASS_ChannelPlay -o "$out/test-exclusive"
ffmpeg -v error -f lavfi -i sine=frequency=1000:duration=3:sample_rate=48000 -ac 2 "$MIDNIGHT_DIR/tone.wav"
ffmpeg -v error -f lavfi -i sine=frequency=500:duration=2:sample_rate=44100 -ac 2 "$MIDNIGHT_DIR/next.wav"
for mode in direct busy dmix wrong-rate mono start-fails one-rate-refused; do
    OUTPUT_TEST=$mode timeout 15 "$out/test-exclusive" "$MIDNIGHT_DIR/tone.wav" "$MIDNIGHT_DIR/next.wav" "$@"
done
