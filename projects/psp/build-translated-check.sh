#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
output="$root/build-psp/translated-check"
if ! command -v psp-config >/dev/null 2>&1; then
    export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
fi
mkdir -p "$output"
python3 "$root/runtime/wasm/tools/extract_pal_leaf.py" \
    --shards "$root/generated/build_shards/base_common" --output "$output/pal_leaf.raw.cpp"
# Keep the translated body intact while selecting only the interfaces this leaf uses.
awk '/^#include / { next } { print }' "$output/pal_leaf.raw.cpp" > "$output/pal_leaf.body"
{
    printf '#include "translated_check.h"\n'
    cat "$output/pal_leaf.body"
} > "$output/pal_leaf.cpp"
cp "$root/projects/psp/translated_check.cpp" "$root/projects/psp/translated_check.h" "$output/"
cp "$root/runtime/src/platform/psp/psp_guest_memory.cpp" "$output/guest_memory.cpp"
make -C "$output" -f "$root/projects/psp/Makefile" \
    LIBS="-lstdc++ -lpspdebug -lpspdisplay -lpspge -lpspctrl -lm" TARGET=wiicompiled_runtime_check 'OBJS=translated_check.o pal_leaf.o guest_memory.o' \
    'PSP_EBOOT_TITLE=WiiCompiled PSP Runtime Check' \
    "EXTRA_CXXFLAGS=-DMKW_PSP_RUNTIME -std=c++20 -O2 -Wall -Wextra -I$root/runtime/include"
