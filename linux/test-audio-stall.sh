#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
export QT_QPA_PLATFORM=offscreen
export PULSE_SERVER=unix:"$PWD/linux/out/missing-pulse"

timeout 6 linux/out/midnight --test-audio-stall

# Stall the same PulseAudio entry point used during Qt device discovery.
cc -x c -shared -fPIC -o linux/out/slow-pulse.so - <<'EOF'
#include <unistd.h>

int pa_context_connect(void *context, const char *server, int flags, void *api)
{
    sleep(12);
    return -1;
}
EOF
timeout 6 env LD_PRELOAD="$PWD/linux/out/slow-pulse.so" linux/out/midnight --test-audio-stall
