#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
if ! command -v psp-config >/dev/null 2>&1; then
    export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
fi
cd "$root"
layout=${MKW_PSP_BANK_LAYOUT_DIR:-build-psp/bank-layout}
translated=${MKW_PSP_TRANSLATED_DIR:-build-psp/translated-size-objects}
services=${MKW_PSP_STARTUP_SERVICES_DIR:-build-psp/startup-services}
sdk=$(psp-config --pspsdk-path)
# Keep PSP course preload, minimap, course shadow, and section startup hooks
# visible across banks. Same-bank calls resolve directly to translated code.
# Split the 0x806f and 0x80214000 banks to fit the contiguous memory
# observed during Grand Prix selection.
# Isolate the group around hot menu routine 0x80098b70.
python3 projects/psp/layout-code-banks.py "$translated/game-translation.o" "$layout" \
    --bank-size "${MKW_PSP_BANK_SIZE:-0x10000}" \
    --max-bank-bytes "${MKW_PSP_MAX_BANK_BYTES:-0x38000}" \
    --bank-dol --linker-script "$sdk/lib/linkfile.prx" \
    --split-rel-bank-at 0x80542878 --split-rel-bank-at 0x807e0028 \
    --split-rel-bank-at 0x808205dc --split-rel-bank-at 0x80555e30 \
    --split-rel-bank-at 0x8062c3a4 --split-rel-bank-at 0x806f6df4 \
    --split-dol-bank-at 0x8021bdc8 --split-dol-bank-at 0x80098000 --split-dol-bank-at 0x8009a000 \
    "$@"
# Service objects provide the memory fallbacks and runtime helpers referenced
# by translated banks. The resident linker resolves their duplicate guest
# entrypoints separately via the replacement object.
psp-ld -r -o "$layout/startup-services.o" "$layout/game-translation.o" \
    "$services"/*.o
make -C "$layout" -f "$root/projects/psp/Makefile" TARGET=wiicompiled_game \
    "OBJS=$root/$layout/startup-services.o" \
    "LDFLAGS=-L$sdk/lib -L$PSPDEV/psp/lib -specs=$sdk/lib/prxspecs -Wl,-q,--gc-sections,-zmax-page-size=128${MKW_PSP_MENU_WRAP_FLAGS:-},-T,$root/$layout/banks.ld" \
    'LIBS=-lstdc++ -latomic -lpspgu -lpspdebug -lpspdisplay -lpspge -lpspctrl -lpsprtc -lm' wiicompiled_game.elf
python3 projects/psp/pack-code-banks.py "$layout/wiicompiled_game.elf" "$layout/StaticR.banks"
python3 projects/psp/generate-bank-entries.py "$layout/wiicompiled_game.elf" "$layout/entries"
export MKW_PSP_SINGLE_GUEST_THREAD MKW_PSP_QA_BANK_CANARY MKW_PSP_COUNT_DISPATCH MKW_PSP_BIND_PAL_GX_SETTERS
printf '%s\n' "$layout"/entries/bank_entries_*.cpp | xargs -P 6 -I '{}' sh -c '
    variant_flags=
    if [ "${MKW_PSP_SINGLE_GUEST_THREAD:-0}" = 1 ]; then variant_flags=-DMKW_PSP_SINGLE_GUEST_THREAD; fi
    if [ "${MKW_PSP_COUNT_DISPATCH:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_COUNT_DISPATCH"; fi
    if [ "${MKW_PSP_BIND_PAL_GX_SETTERS:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_BIND_PAL_GX_SETTERS"; fi
    if [ "${MKW_PSP_QA_BANK_CANARY:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_QA_BANK_CANARY"; fi
    psp-g++ -std=c++20 -DMKW_PSP_RUNTIME $variant_flags -Os -ffunction-sections -fdata-sections \
        -Iruntime/include -Iruntime/src/platform/psp -I. -c "$1" -o "${1%.cpp}.o"
' sh '{}'
psp-ld -r -o "$layout/bank-entries.o" "$layout"/entries/bank_entries_*.o
sh projects/psp/link-resident-game.sh
