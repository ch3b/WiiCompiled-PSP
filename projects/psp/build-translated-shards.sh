#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
if ! command -v psp-g++ >/dev/null 2>&1; then
    export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
fi
cd "$root"
case "${1:-all}" in
    all) set -- generated/build_shards/base_common/*.cpp generated/build_shards/base_registration/*.cpp ;;
    registration) set -- generated/build_shards/base_registration/*.cpp ;;
    *) echo "Usage: $0 [all|registration]" >&2; exit 2 ;;
esac
if [ ! -f "$1" ]; then
    echo "Generate the base game translation shards first." >&2
    exit 1
fi
case "${MKW_PSP_OPT:-O0}" in
    O0) output="$root/build-psp/translated-objects" ;;
    Os) output="$root/build-psp/translated-size-objects" ;;
    Oz) output="$root/build-psp/translated-oz-objects" ;;
    *) echo "MKW_PSP_OPT must be O0, Os, or Oz." >&2; exit 2 ;;
esac
output=${MKW_PSP_TRANSLATED_DIR:-"$output"}
export MKW_PSP_OPT="${MKW_PSP_OPT:-O0}"
mkdir -p "$output"
export MKW_PSP_OBJECT_OUTPUT="$output"
MKW_PSP_TRANSLATED_TRACE_FLAG=
if [ "${MKW_PSP_BOOT_TRACE:-0}" = 1 ]; then
    MKW_PSP_TRANSLATED_TRACE_FLAG=-DMKW_PSP_BOOT_TRACE
fi
export MKW_PSP_TRANSLATED_TRACE_FLAG
printf '%s\n' "$@" | xargs -P 6 -I '{}' sh -c '
    set -eu
    name=${1##*/}
    object="$MKW_PSP_OBJECT_OUTPUT/${name%.cpp}.o"
    # Switch jump tables land in read-only sections that are not banked with
    # their translated function. Use branches so banked code never jumps
    # through an unresident table.
    psp-g++ -std=c++20 -DMKW_PSP_RUNTIME $MKW_PSP_TRANSLATED_TRACE_FLAG "-$MKW_PSP_OPT" -fno-jump-tables \
        -ffunction-sections -fdata-sections -Iruntime/include -Igenerated -I. \
        -c "$1" -o "$object.tmp" 2>"$object.log"
    mv "$object.tmp" "$object"
' sh '{}'
