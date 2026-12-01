#!/bin/sh
# Rebuild all guest and resident objects for each ABI-affecting variant.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
case "${1:-}" in
    control|globals|pure|counts|compat|widen|ranges|glyph-quad|text-o2|fastcall-gx) ;;
    *) echo "Expected control, globals, pure, counts, compat, widen, ranges, glyph-quad, text-o2 or fastcall-gx" >&2; exit 2 ;;
esac
export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
export PATH="$PSPDEV/bin:$PATH"
out=${MKW_PSP_MENU_EXPERT_DIR:-build-psp/menu-expert-full-$1}
case "$out" in build-psp/*) ;; *) exit 2 ;; esac
test ! -e "$out"
export MKW_PSP_TRANSLATED_DIR="$out/objects" MKW_PSP_STARTUP_SERVICES_DIR="$out/services"
export MKW_PSP_BANK_LAYOUT_DIR="$out/layout" MKW_PSP_RESIDENT_DIR="$out/link"
export MKW_PSP_QA_PERF=1 MKW_PSP_QA_AUTOCONFIRM=1 MKW_PSP_COMPACT_BANK_RELOCS=1 MKW_PSP_MEM2_MIB=12
export MKW_PSP_MENU_GLYPH_RUNS=1 MKW_PSP_SKIP_STARTUP_PARTIAL=1
export MKW_PSP_MENU_RESIDENT_LIST=build-psp/menu-glyph-runs/link/resident-symbols.txt
case "$1" in
    globals) export MKW_PSP_SINGLE_GUEST_THREAD=1 ;;
    counts) export MKW_PSP_COUNT_DISPATCH=1 ;;
    pure|compat|widen|ranges|glyph-quad|text-o2|fastcall-gx) export MKW_PSP_SINGLE_GUEST_THREAD=1 MKW_PSP_PURE_GX_SETTERS=1 ;;
esac
case "$1" in
    widen|compat) export MKW_PSP_FAST_SINGLE_WIDEN=1 ;;
esac
case "$1" in
    ranges|compat) export MKW_PSP_RESOLVE_READ_RANGES=1 ;;
esac
case "$1" in
    glyph-quad|compat) export MKW_PSP_NATIVE_GLYPH_QUAD=1 ;;
esac
case "$1" in
    text-o2|compat) export MKW_PSP_TEXT_WRITER_O2=1 ;;
    fastcall-gx) export MKW_PSP_BIND_PAL_GX_SETTERS=1 ;;
esac
sh projects/psp/build-translated-shards.sh
psp-ld -r -o "$out/objects/game-translation.o" "$out/objects/"*.o
sh projects/psp/build-startup-services.sh
sh projects/psp/build-code-banks.sh
python3 projects/psp/stage-qa-build.py build-psp/menu-glyph-runs/candidate "$out/link" "$out/package"
