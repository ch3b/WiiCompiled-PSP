#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
if ! command -v psp-config >/dev/null 2>&1; then
    export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
fi
output="$root/build-psp/game-link"
mkdir -p "$output"
LDFLAGS="${LDFLAGS:+$LDFLAGS }-Wl,--gc-sections" \
make -C "$output" -W "$root/build-psp/startup-services-partial.o" -f "$root/projects/psp/Makefile" TARGET=wiicompiled_game \
    "OBJS=$root/build-psp/startup-services-partial.o" \
    'LIBS=-lstdc++ -latomic -lpspgu -lpspdebug -lpspdisplay -lpspge -lpspctrl -lpsprtc -lm' \
    wiicompiled_game.elf
