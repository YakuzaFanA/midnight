#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
out=linux/out
MIDNIGHT_DIR=$(mktemp -d)
export MIDNIGHT_DIR
export MIDNIGHT_DATA="$MIDNIGHT_DIR"
trap 'rm -rf -- "$MIDNIGHT_DIR"' EXIT
# Only substitute device discovery and negotiation. BASS still decodes, mixes and plays on its no-sound device.
c++ -std=c++20 -Ilinux/bass -x c++ -c -o "$out/test-output.o" - <<'CPP'
#include "bass.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

static bool direct;
static DWORD requested;
static bool busyNow;  // the last open failed because the card was not free yet
static bool scenario(const char* name) { return !strcmp(getenv("OUTPUT_TEST"), name); }

extern "C" {
BOOL __real_BASS_Init(int, DWORD, DWORD, void*, void*);
BOOL __wrap_BASS_Init(int index, DWORD rate, DWORD flags, void*, void*)
{
    direct = index == 2 && !(flags & BASS_DEVICE_DMIX);
    if (index)  // every real output opened, with the sound server's target
        if (FILE* log = fopen((std::string(getenv("MIDNIGHT_DIR")) + "/inits-" + getenv("OUTPUT_TEST")).c_str(), "a")) {
            const char* node = getenv("PIPEWIRE_NODE");
            fprintf(log, "%d %s\n", index, node ? node : "-");
            fclose(log);
        }
    requested = rate;
    static bool late = true;
    busyNow = direct && scenario("late") && late;
    if (busyNow) {
        late = false;
        return FALSE;
    }
    if (direct && (scenario("busy") || (scenario("one-rate-refused") && rate == 48000) ||
                   ((scenario("fixed-rate") || scenario("dither")) && rate != 48000) ||
                   scenario("skips") || scenario("no-server") ||
                   (scenario("held") && access((std::string(getenv("MIDNIGHT_DIR")) + "/released").c_str(), F_OK)) ||
                   scenario("kept")))
        return FALSE;
    if (direct)  // one byte for each time the hardware is opened
        if (FILE* opens = fopen((std::string(getenv("MIDNIGHT_DIR")) + "/opens-" + getenv("OUTPUT_TEST")).c_str(), "a")) {
            fputc('x', opens);
            fclose(opens);
        }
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

// bassio::DitherStep: a step large enough to measure, in the one mode that looks for it.
float __wrap__ZN6bassio10DitherStepEi(int) { return scenario("dither") ? 1.f / 256 : 0.f; }

int __real_BASS_ErrorGetCode();
int __wrap_BASS_ErrorGetCode() { return busyNow ? BASS_ERROR_BUSY : __real_BASS_ErrorGetCode(); }

BOOL __real_BASS_ChannelPlay(DWORD, BOOL);
BOOL __wrap_BASS_ChannelPlay(DWORD channel, BOOL restart)
{
    return !(direct && scenario("start-fails")) && __real_BASS_ChannelPlay(channel, restart);
}
}
CPP
read -ra flags <<< "$(pkg-config --cflags --libs Qt6Widgets Qt6Multimedia Qt6DBus)"
c++ -std=c++20 -fPIC -DQT_NO_KEYWORDS -Ilinux -Iapp linux/test_exclusive.cpp "$out"/{audio.cpp,bassio.cpp,test-output}.o \
    "${flags[@]}" -Llinux/bass -lbass -lbassmix -Wl,-rpath,'$ORIGIN' \
    -Wl,--wrap=BASS_Init,--wrap=BASS_GetDeviceInfo,--wrap=BASS_GetInfo,--wrap=BASS_ChannelPlay,--wrap=BASS_ErrorGetCode,--wrap=_ZN6bassio10DitherStepEi -o "$out/test-exclusive"
# A fake sound server: it has a sink for the test card in one mode, so the real one is never looked at.
mkdir "$MIDNIGHT_DIR/bin"
cat > "$MIDNIGHT_DIR/bin/pactl" <<'SH'
#!/bin/sh
name=fake_sink
[ -f "$MIDNIGHT_DIR/sink-name" ] && name=$(cat "$MIDNIGHT_DIR/sink-name")
case "$OUTPUT_TEST" in
no-server) exit 1 ;;
server|renamed) printf 'Sink #1\n\tName: %s\n\tProperties:\n\t\talsa.card = "0"\n\t\talsa.device = "0"\n' "$name" ;;
pulse) # PulseAudio lists the device before the card
    printf 'Sink #1\n\tName: %s\n\tProperties:\n\t\talsa.device = "0"\n\t\talsa.card = "0"\n' "$name" ;;
esac
SH
chmod +x "$MIDNIGHT_DIR/bin/pactl"
export PATH="$MIDNIGHT_DIR/bin:$PATH"
ffmpeg -v error -f lavfi -i sine=frequency=1000:duration=3:sample_rate=48000 -ac 2 "$MIDNIGHT_DIR/tone.wav"
ffmpeg -v error -f lavfi -i sine=frequency=500:duration=2:sample_rate=44100 -ac 2 "$MIDNIGHT_DIR/next.wav"
ffmpeg -v error -f lavfi -i "aevalsrc='if(gte(t,1),0.5*sin(2*PI*440*t),0)':s=44100:d=3" -ac 2 "$MIDNIGHT_DIR/onset.wav"
ffmpeg -v error -f lavfi -i "aevalsrc='0.5*sin(2*PI*700*t)':s=48000:d=2" -ac 2 "$MIDNIGHT_DIR/voice.wav"
for mode in direct busy dmix wrong-rate mono start-fails one-rate-refused fixed-rate held kept dither visualizer late voice server pulse renamed skips no-server; do
    # A private bus: the tests must never ask the real sound server for a card.
    OUTPUT_TEST=$mode dbus-run-session -- timeout 15 "$out/test-exclusive" "$MIDNIGHT_DIR/tone.wav" "$MIDNIGHT_DIR/next.wav" "$@"
done
