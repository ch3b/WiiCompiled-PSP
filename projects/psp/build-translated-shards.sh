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
    generated/build_shards/base_common/*.cpp) set -- "$1" ;;
    *) echo "Usage: $0 [all|registration|generated/build_shards/base_common/SHARD.cpp]" >&2; exit 2 ;;
esac
if [ ! -f "$1" ]; then
    echo "Generate the base game translation shards first." >&2
    exit 1
fi
case "${MKW_PSP_OPT:-Os}" in
    O0) output="$root/build-psp/translated-objects" ;;
    Os) output="$root/build-psp/translated-size-objects" ;;
    Oz) output="$root/build-psp/translated-oz-objects" ;;
    *) echo "MKW_PSP_OPT must be O0, Os, or Oz." >&2; exit 2 ;;
esac
output=${MKW_PSP_TRANSLATED_DIR:-"$output"}
export MKW_PSP_OPT="${MKW_PSP_OPT:-Os}"
mkdir -p "$output"
export MKW_PSP_OBJECT_OUTPUT="$output"
MKW_PSP_TRANSLATED_TRACE_FLAG=
if [ "${MKW_PSP_BOOT_TRACE:-0}" = 1 ]; then
    MKW_PSP_TRANSLATED_TRACE_FLAG=-DMKW_PSP_BOOT_TRACE
fi
export MKW_PSP_TRANSLATED_TRACE_FLAG
find_shard() {
    pattern="^#line 1 \"func_$1.cpp\"\$"
    if command -v rg >/dev/null 2>&1; then
        rg -l "$pattern" generated/build_shards/base_common
    else
        grep -El "$pattern" generated/build_shards/base_common/*.cpp
    fi
}
MKW_PSP_STREAM_CURSOR_SHARD=
MKW_PSP_AX_CURSOR_SHARD=
MKW_PSP_MENU_MATERIAL_SHARD=
MKW_PSP_MENU_PICTURE_SHARD=
if [ "${MKW_PSP_STREAM_CURSOR_GUARD:-0}" = 1 ]; then
    MKW_PSP_STREAM_CURSOR_SHARD=$(find_shard 800A7410)
    test -f "$MKW_PSP_STREAM_CURSOR_SHARD"
fi
if [ "${MKW_PSP_AX_CURSOR_NORMALIZE:-0}" = 1 ]; then
    MKW_PSP_AX_CURSOR_SHARD=$(find_shard 8008A390)
    test -f "$MKW_PSP_AX_CURSOR_SHARD"
fi
if [ "${MKW_PSP_NATIVE_MENU_GX:-0}" = 1 ]; then
    MKW_PSP_MENU_MATERIAL_SHARD=$(find_shard 80081210)
    MKW_PSP_MENU_PICTURE_SHARD=$(find_shard 8007B220)
    test -f "$MKW_PSP_MENU_MATERIAL_SHARD"
    test -f "$MKW_PSP_MENU_PICTURE_SHARD"
fi
MKW_PSP_MENU_GLYPH_RUNS_SHARD=
if [ "${MKW_PSP_MENU_GLYPH_RUNS:-0}" = 1 ]; then
    MKW_PSP_MENU_GLYPH_RUNS_SHARD=$(find_shard 805CEE08)
    test -f "$MKW_PSP_MENU_GLYPH_RUNS_SHARD"
fi
export MKW_PSP_MENU_GLYPH_RUNS_SHARD
MKW_PSP_MENU_GLYPH_SHARD=
if [ "${MKW_PSP_NATIVE_GLYPH_QUAD:-0}" = 1 ]; then
    MKW_PSP_MENU_GLYPH_SHARD=$(find_shard 805CF598)
    test -f "$MKW_PSP_MENU_GLYPH_SHARD"
fi
export MKW_PSP_MENU_GLYPH_SHARD
export MKW_PSP_STREAM_CURSOR_SHARD MKW_PSP_AX_CURSOR_SHARD
export MKW_PSP_MENU_MATERIAL_SHARD MKW_PSP_MENU_PICTURE_SHARD
export MKW_PSP_FAST_SINGLE_WIDEN="${MKW_PSP_FAST_SINGLE_WIDEN:-0}"
export MKW_PSP_RESOLVE_READ_RANGES="${MKW_PSP_RESOLVE_READ_RANGES:-0}"
printf '%s\n' "$@" | xargs -P 6 -I '{}' sh -c '
    set -eu
    name=${1##*/}
    object="$MKW_PSP_OBJECT_OUTPUT/${name%.cpp}.o"
    source="$1"
    trap '\''rm -f "$object.cursor.cpp" "$object.widen.cpp" "$object.picture.cpp" "$object.material.cpp" "$object.glyph.cpp" "$object.runs.cpp" "$object.text.cpp"'\'' 0
    if [ "$source" = "$MKW_PSP_STREAM_CURSOR_SHARD" ] || [ "$source" = "$MKW_PSP_AX_CURSOR_SHARD" ]; then
        source="$object.cursor.cpp"
        if [ "$1" = "$MKW_PSP_AX_CURSOR_SHARD" ]; then
            python3 projects/psp/guard-stream-cursor.py --normalize-ax "$1" "$source"
        else
            python3 projects/psp/guard-stream-cursor.py "$1" "$source"
        fi
    fi
    if [ "$1" = "$MKW_PSP_MENU_PICTURE_SHARD" ]; then
        python3 projects/psp/profile-scene-draw.py "$source" "$object.picture.cpp" picture-native-gx
        source="$object.picture.cpp"
    fi
    if [ "$1" = "$MKW_PSP_MENU_MATERIAL_SHARD" ]; then
        python3 projects/psp/profile-scene-draw.py "$source" "$object.material.cpp" material-gx-calls
        source="$object.material.cpp"
    fi
    if [ "$1" = "$MKW_PSP_MENU_GLYPH_RUNS_SHARD" ]; then
        python3 projects/psp/profile-scene-draw.py "$source" "$object.runs.cpp" glyph-runs
        source="$object.runs.cpp"
    fi
    if [ "$1" = "$MKW_PSP_MENU_GLYPH_SHARD" ]; then
        python3 projects/psp/profile-scene-draw.py "$source" "$object.glyph.cpp" glyph-native-quad
        source="$object.glyph.cpp"
    fi
    widen_flag=
    if [ "${MKW_PSP_TEXT_WRITER_O2:-0}" = 1 ] &&
        grep -Eq "^#line 1 .func_(805CEE08|805CF2BC|805CF598|805CF680|805CF7E4)\.cpp.$" "$source"; then
        python3 projects/psp/profile-scene-draw.py "$source" "$object.text.cpp" text-o2
        source="$object.text.cpp"
    fi
    if [ "$MKW_PSP_FAST_SINGLE_WIDEN" = 1 ]; then
        # Existing local shards may have been emitted before the translator
        # started naming this conversion explicitly.
        widened="$object.widen.cpp"
        sed -e "s/static_cast<double>(PpcForceSingleValueInline(/PpcWidenRoundedSingleInline(PpcForceSingleValueInline(/g" \
            -e "s/static_cast<double>(static_cast<float>(/PpcWidenRoundedSingleInline(static_cast<float>(/g" \
            "$source" > "$widened"
        source="$widened"
        widen_flag=-DMKW_PSP_FAST_SINGLE_WIDEN
    fi
    # Switch jump tables land in read-only sections that are not banked with
    # their translated function. Use branches so banked code never jumps
    # through an unresident table.
    range_flag=
    if [ "$MKW_PSP_RESOLVE_READ_RANGES" = 1 ]; then range_flag=-DMKW_PSP_RESOLVE_READ_RANGES; fi
    variant_flags=
    if [ "${MKW_PSP_SINGLE_GUEST_THREAD:-0}" = 1 ]; then variant_flags=-DMKW_PSP_SINGLE_GUEST_THREAD; fi
    if [ "${MKW_PSP_COUNT_DISPATCH:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_COUNT_DISPATCH"; fi
    if [ "${MKW_PSP_PURE_GX_SETTERS:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_PURE_GX_SETTERS"; fi
    if [ "${MKW_PSP_BIND_PAL_GX_SETTERS:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_BIND_PAL_GX_SETTERS"; fi
    psp-g++ -std=c++20 $variant_flags -DMKW_PSP_RUNTIME $MKW_PSP_TRANSLATED_TRACE_FLAG $widen_flag $range_flag "-$MKW_PSP_OPT" -fno-jump-tables \
        -ffunction-sections -fdata-sections -I"$(psp-config --pspsdk-path)/include" -Iruntime/include -Igenerated -I. -I"${1%/*}" \
        -c "$source" -o "$object.tmp" 2>"$object.log"
    mv "$object.tmp" "$object"
' sh '{}'
