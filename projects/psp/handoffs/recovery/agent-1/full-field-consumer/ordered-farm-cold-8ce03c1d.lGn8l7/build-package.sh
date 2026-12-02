#!/bin/bash
set -euo pipefail

fixture=$(cd "$(dirname "$0")" && pwd)
source_dir="$fixture/source/projects/psp"
platform="$fixture/source/runtime/src/platform/psp"
kinoko="$fixture/kinoko"
kinoko_lib="$fixture/kinoko-build/liblibkinoko.a"
release="/Users/cameronhb/.codex/worktrees/psp-consolidated/Wiicompiled/build-psp/consolidated/field-8ce03c1d-release"
indexes="/Users/cameronhb/.codex/worktrees/7a4a/Wiicompiled/build-psp/roster-work/field-index-handoff-8ce03c1d.8VcXWm"
export PSPDEV=/Users/cameronhb/Developer/Wiicompiled/build-psp/phase2-coordination/toolchains/v20261202/pspdev
export PATH="$PSPDEV/bin:$PATH"

mkdir -p "$fixture/package"
cd "$fixture/package"
(cd "$release" && shasum -a 256 -c "$indexes/field-8ce03c1d-input.sha256")
(cd "$indexes" && shasum -a 256 -c compact-indexes.sha256)

resources=()
while read -r expected asset; do
    [[ "$asset" == EBOOT.PBP ]] && continue
    mkdir -p "$(dirname "$asset")"
    cp -c "$release/$asset" "$asset"
    printf '%s  %s\n' "$expected" "$asset" | shasum -a 256 -c -
    resources+=("$asset")
done < "$release/package.sha256"
while read -r expected asset; do
    mkdir -p "$(dirname "$asset")"
    cp -c "$indexes/$asset" "$asset"
    printf '%s  %s\n' "$expected" "$asset" | shasum -a 256 -c -
    resources+=("$asset")
done < "$indexes/compact-indexes.sha256"

objects=()
for unit in "$source_dir/native-course/"{drive-main,preview,kinoko-drive,grand-prix-items,farm-actors}.cpp \
            "$source_dir/native-menu/native-boot.cpp" "$platform/"{psp_native_cup_state,psp_native_cup_page}.cpp; do
    object=$(basename "${unit%.cpp}").o
    psp-g++ -std=c++23 -O2 -Wall -Wextra -fshort-wchar -DREVOLUTION -DMKW_PSP_NATIVE_BOOT=1 \
        -DMKW_PSP_NATIVE_DRIVE=1 -DMKW_PSP_KINOKO=1 -DMKW_PSP_KART_BANK=1 \
        -DMKW_PSP_FARM_ACTORS=1 -DMKW_PSP_RACE_BENCH=1 -DMKW_PSP_QA_DIRECT_COURSE=1 \
        -I"$platform" -I"$(psp-config --pspsdk-path)/include" \
        -isystem "$kinoko/include" -isystem "$kinoko/source" -c "$unit" -o "$object"
    objects+=("$object")
done
make -f "$source_dir/Makefile" TARGET=luigi-drive "OBJS=${objects[*]}" \
    'PSP_EBOOT_TITLE=WiiCompiled PSP' \
    "LIBS=$kinoko_lib -lpspgum -lpspgu -lpspvfpu -lpspdisplay -lpspge -lpspctrl -lpsppower -lstdc++ -lm"
shasum -a 256 EBOOT.PBP "${resources[@]}" > package.sha256
shasum -a 256 -c package.sha256
