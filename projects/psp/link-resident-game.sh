#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
if ! command -v psp-config >/dev/null 2>&1; then
    export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
fi
cd "$root"
layout=${MKW_PSP_BANK_LAYOUT_DIR:-build-psp/bank-layout}
output=${MKW_PSP_RESIDENT_DIR:-build-psp/bank-resident}
sdk_include="$(psp-config --pspsdk-path)/include"
mkdir -p "$output"
psp-nm -g --defined-only "$layout/bank-entries.o" |
    awk '$2 == "T" && $3 ~ /^func_/ { print $3 }' > "$output/weaken.txt"
test -s "$output/weaken.txt"
# The silent PSP audio backend overrides the resident Wii sound-group loader.
printf '%s\n' func_800A28B0 >> "$output/weaken.txt"
# The matrix concat has a PSP-native override; retain its translated body as
# the fallback and prevent the bank trampoline from winning symbol resolution.
printf '%s\n' func_80199D64 >> "$output/weaken.txt"
python3 projects/psp/bank-address-map.py "$layout/wiicompiled_game.elf" "$output"
psp-gcc -c "$output/literals.S" -o "$output/literals.o"
set_trace=
set --
if [ "${MKW_PSP_BOOT_TRACE:-0}" = 1 ]; then
    set_trace=-DMKW_PSP_BOOT_TRACE
fi
set_boot_sampler=
boot_bank_targets=
if [ "${MKW_PSP_BOOT_SAMPLER:-0}" = 1 ]; then
    set_boot_sampler=-DMKW_PSP_BOOT_SAMPLER
    boot_bank_targets=$(psp-nm --defined-only "$layout/wiicompiled_game.elf" |
        awk '
            $3 == "func_800AEF80" { print "-DMKW_PSP_BOOT_ENTRY_LIST_APPEND=0x" $1 "u" }
            $3 == "func_8023883C" { print "-DMKW_PSP_BOOT_ENTRY_METER=0x" $1 "u" }
            $3 == "func_80008E7C" { print "-DMKW_PSP_BOOT_ENTRY_8E7C=0x" $1 "u" }
            $3 == "func_80008E80" { print "-DMKW_PSP_BOOT_ENTRY_8E80=0x" $1 "u" }
        ')
fi
variant_flags=
if [ "${MKW_PSP_SINGLE_GUEST_THREAD:-0}" = 1 ]; then variant_flags=-DMKW_PSP_SINGLE_GUEST_THREAD; fi
if [ "${MKW_PSP_COUNT_DISPATCH:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_COUNT_DISPATCH"; fi
if [ "${MKW_PSP_BIND_PAL_GX_SETTERS:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_BIND_PAL_GX_SETTERS"; fi
if [ "${MKW_PSP_QA_BANK_CANARY:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_QA_BANK_CANARY"; fi
set_qa_perf=
if [ "${MKW_PSP_QA_PERF:-0}" = 1 ]; then
    set_qa_perf=-DMKW_PSP_QA_PERF
fi
set_layout_profile=
if [ -n "$set_trace$set_qa_perf" ]; then
    set_layout_profile=$(psp-nm --defined-only "$layout/wiicompiled_game.elf" |
        awk '
            $3 == "func_80078EF0" { print "-DMKW_PSP_PANE_CALC_ENTRY=0x" $1 "u" }
            $3 == "func_8019A188" { print "-DMKW_PSP_ROTATION_ENTRY=0x" $1 "u" }
            $3 == "func_8007A970" { print "-DMKW_PSP_LAYOUT_CALC_ENTRY=0x" $1 "u" }
            $3 == "func_8007A990" { print "-DMKW_PSP_LAYOUT_DRAW_ENTRY=0x" $1 "u" }
            $3 == "func_800791F0" { print "-DMKW_PSP_PANE_DRAW_ENTRY=0x" $1 "u" }
            $3 == "func_80564D60" { print "-DMKW_PSP_SCENE_MAIN_ENTRY=0x" $1 "u" }
            $3 == "func_8051B9D4" { print "-DMKW_PSP_SCENE_CAPTURE_ENTRY=0x" $1 "u" }
        ')
fi
cat >> "$output/weaken.txt" <<'EOF'
func_8051D4D4
func_805573CC
func_802226D8
func_80518E10
func_8051BC78
func_8062C3A4
func_80630094
func_805EB7A0
func_801B7410
func_805EABB8
func_80837720
func_8083761C
func_806224F8
func_8083FBB8
func_805F5230
func_80848568
func_808487EC
func_8077F570
func_807459E4
func_80672CC8
func_80177740
func_800A28B0
func_800CCC80
func_801BF5C4
func_80541A70
func_805419AC
func_8023E90C
func_8023EF90
func_807E0028
func_8077318C
func_808205DC
EOF
# A small set of translated menu functions can live next to their callers.
# Keep the bank image intact for already-linked intra-bank calls. External
# calls resolve to the original implementation in the resident module.
menu_symbols=${MKW_PSP_MENU_RESIDENT_LIST:-}
if [ -z "$menu_symbols" ] && [ "${MKW_PSP_BOOT_TRACE:-0}" = 1 ]; then
    menu_symbols="$root/projects/psp/menu-resident.txt"
fi
race_symbols=${MKW_PSP_RACE_RESIDENT_LIST:-}
: > "$output/resident-symbols.txt"
for symbols in "$menu_symbols" "$race_symbols"; do
    if [ -n "$symbols" ] && [ -s "$symbols" ]; then
        cat "$symbols" >> "$output/resident-symbols.txt"
    fi
done
sort -u "$output/resident-symbols.txt" -o "$output/resident-symbols.txt"
: > "$output/menu-sections.rsp"
: > "$output/menu-stubs.txt"
if [ -s "$output/resident-symbols.txt" ]; then
    awk 'NR==FNR { keep[$1]=1; next }
         /=/ { split($0, halves, "="); n=split(halves[1], parts, ".")
               if (parts[n] in keep) print "--rename-section", halves[2] "=" halves[1] }' \
        "$output/resident-symbols.txt" "$layout/rename-sections.rsp" > "$output/menu-sections.rsp"
    awk 'NF {print $1, "PspUnusedBankStub_" $1}' "$output/resident-symbols.txt" > "$output/menu-stubs.txt"
fi
psp-objcopy @"$output/menu-sections.rsp" --globalize-symbols="$output/globalize.txt" --weaken-symbols="$output/weaken.txt" \
    --redefine-sym func_80243080=PspOriginalTextureBufferInit \
    "$@" \
    "$layout/game-translation.o" "$output/translation.o"
set_matrix_unit=
if [ "${MKW_PSP_MATRIX_UNIT_PRODUCT:-1}" = 1 ]; then
    set_matrix_unit=-DMKW_PSP_MATRIX_UNIT_PRODUCT
fi
psp-g++ -std=c++20 -DMKW_PSP_RUNTIME $variant_flags $set_trace $set_boot_sampler $set_qa_perf $set_layout_profile $boot_bank_targets -Os -ffunction-sections -fdata-sections -I"$sdk_include" \
    -Iruntime/include -c runtime/src/platform/psp/psp_code_banks.cpp -o "$output/banks.o"
psp-g++ -std=c++20 -DMKW_PSP_RUNTIME $variant_flags -DMKW_PSP_BANKED $set_trace $set_boot_sampler $set_qa_perf $set_matrix_unit -Os -ffunction-sections -fdata-sections \
    -Iruntime/include -Iruntime/src -I"$sdk_include" -I. \
    -c runtime/src/platform/psp/psp_game_boot.cpp -o "$output/banked_boot.o"
psp-objcopy --redefine-syms="$output/menu-stubs.txt" --redefine-sym func_8000B5C8=PspOriginalRipFromDisc \
    --redefine-sym func_80199D64=PspOriginalMatrixConcat \
    --redefine-sym func_800841B0=PspOriginalLayoutResourceLookup \
    --redefine-sym func_801B7410=PspOriginalTplPaletteInit \
    --redefine-sym func_8007A170=PspOriginalLayoutBuild \
    --redefine-sym func_80229DCC=PspOriginalGuestNew \
    --redefine-sym func_80229E04=PspOriginalGuestNewAlignedArray \
    --redefine-sym func_80229DF0=PspOriginalGuestNewArray \
    --redefine-sym func_80199B98=PspOriginalMemAllocatorAlloc \
    --redefine-sym func_80199BA8=PspOriginalMemAllocatorFree \
    --redefine-sym func_80226C04=PspOriginalExpHeapAlloc \
    --redefine-sym func_80229814=PspOriginalHeapAlloc \
    --redefine-sym func_80218A64=PspOriginalGradientTextureInit \
    --redefine-sym func_80226AC8=PspOriginalExpHeapCreate \
    --redefine-sym func_8051D4D4=PspOriginalHomeMenuCreate \
    --redefine-sym func_802114F0=PspOriginalExpAudioInit \
    --redefine-sym func_8021318C=PspOriginalSoundHeapInit \
    --redefine-sym func_805573CC=PspOriginalModelPlayAnm \
    --redefine-sym func_802226D8=PspOriginalDvdRipper \
    --redefine-sym func_80518E10=PspOriginalArchiveLoad \
    --redefine-sym func_8051BC78=PspOriginalGameSceneDraw \
    --redefine-sym func_8062C3A4=PspOriginalCreateSectionPages \
    --redefine-sym func_80630094=PspOriginalAddInitialLayers \
    --redefine-sym func_805EB7A0=PspOriginalLicenseClick \
    --redefine-sym func_805EABB8=PspOriginalLicenseInit \
    --redefine-sym func_80837720=PspOriginalLoadNextMenuPage \
    --redefine-sym func_8083761C=PspOriginalLoadNextMenuPageWithDelay \
    --redefine-sym func_806224F8=PspOriginalSectionUpdate \
    --redefine-sym func_8083FBB8=PspOriginalGrandPrixClassBack \
    --redefine-sym func_805F5230=PspOriginalModelRendererInit \
    --redefine-sym func_80848568=PspOriginalMiiSelectActivate \
    --redefine-sym func_808487EC=PspOriginalMiiSelectClick \
    --redefine-sym func_8077F570=PspOriginalMiiRenderInit \
    --redefine-sym func_807459E4=PspOriginalMotionInit \
    --redefine-sym func_80672CC8=PspOriginalWiiConnect24SaveInit \
    --weaken-symbol func_80177740 \
    --weaken-symbol func_800A28B0 \
    --weaken-symbol func_800CCC80 \
    --weaken-symbol func_801BF5C4 \
    --weaken-symbol func_80541A70 \
    --weaken-symbol func_805419AC \
    --weaken-symbol func_8023E90C \
    --weaken-symbol func_8023EF90 \
    --weaken-symbol func_807E0028 \
    --weaken-symbol func_8077318C \
    --weaken-symbol func_808205DC \
    --weaken-symbol func_805573CC \
    "$layout/bank-entries.o" "$output/bank-entries.o"
set -- "$output/translation.o" "$output/bank-entries.o" "$output/banks.o" \
    "$output/literals.o" "$output/banked_boot.o"
default_mem2=6
if [ -f "$layout/mem2-mib.txt" ]; then read -r default_mem2 < "$layout/mem2-mib.txt"; fi
mem2=${MKW_PSP_MEM2_MIB:-$default_mem2}
case "$mem2" in
    12.5) mem2=12; mem2_extra=512 ;;
    11.5) mem2=11; mem2_extra=512 ;;
    10.5) mem2=10; mem2_extra=512 ;;
    10.75) mem2=10; mem2_extra=768 ;;
    6|7|8|9|10|11|12|13|14|15|16) ;;
    *) echo "MKW_PSP_MEM2_MIB must be 10.5, 10.75, 11.5, 12.5, or an integer from 6 to 16" >&2; exit 2 ;;
esac
for source in runtime/src/memory.cpp runtime/src/platform/psp/psp_guest_memory.cpp; do
    unit=${source##*/}
    unit=${unit%.cpp}
    psp-g++ -std=c++20 -DMKW_PSP_RUNTIME $variant_flags $set_trace $set_boot_sampler "-DMKW_PSP_MEM2_MIB=$mem2" \
        "-DMKW_PSP_MEM2_EXTRA_KIB=${mem2_extra:-0}" -DTARGET_PC \
        -Os -ffunction-sections -fdata-sections -Iruntime/include -Iruntime/src -I"$sdk_include" \
        -Iruntime/third_party/toml11 -I. -c "$source" -o "$output/$unit.o"
    set -- "$@" "$output/$unit.o"
done
services=${MKW_PSP_STARTUP_SERVICES_DIR:-build-psp/startup-services}
for object in "$services"/*.o; do
    case "${object##*/}" in
        psp_game_boot.o|memory.o|psp_guest_memory.o) ;;
        *) set -- "$@" "$object" ;;
    esac
done
psp-ld -r -o "$output/startup.o" "$@"
python3 projects/psp/bank-resident-roots.py "$layout/wiicompiled_game.elf" "$output/roots.rsp"
sed 's/^/--undefined=/' "$output/globalize.txt" >> "$output/roots.rsp"
awk '/^\.globl / { print "--undefined=" $2 }' "$output/literals.S" >> "$output/roots.rsp"
# Banked translated instructions still call the generic-memory fallbacks when
# they access unmapped or boundary-crossing guest addresses. Their template
# definitions are weak, so --gc-sections can otherwise discard them even
# though the bank sections need them at runtime.
psp-nm -u "$output/startup.o" |
    awk '$NF ~ /^_ZN12MemoryInline/ && $NF ~ /Fallback/ { print "--undefined=" $NF }' \
    | sort -u >> "$output/roots.rsp"
LDFLAGS="${LDFLAGS:+$LDFLAGS }-Wl,--gc-sections${MKW_PSP_MENU_WRAP_FLAGS:-},@$root/$output/roots.rsp" \
make -C "$output" -f "$root/projects/psp/Makefile" TARGET=wiicompiled_game \
    "OBJS=$root/$output/startup.o" \
    'LIBS=-lstdc++ -latomic -lpspgu -lpspdebug -lpspdisplay -lpspge -lpspctrl -lpsprtc -lpsppower -lm' \
    wiicompiled_game.elf
python3 projects/psp/bank-address-map.py "$layout/wiicompiled_game.elf" "$output" \
    --resident "$output/wiicompiled_game.elf"
# The final map binds external translated calls to resident PSP addresses. Bake
# those stable addresses into the external bank file to avoid millions of
# cache/hash lookups while loading and relocating menu code at runtime.
set --
if [ "${MKW_PSP_COMPACT_BANK_RELOCS:-0}" = 1 ]; then set -- --compact-jumps; fi
python3 projects/psp/prelink-bank-relocations.py "$layout/StaticR.banks" \
    "$output/StaticR.map" "$output/StaticR.banks" "$@"
psp-prxgen "$output/wiicompiled_game.elf" "$output/wiicompiled_game.prx"
python3 projects/psp/fix-prx-relocations.py "$output/wiicompiled_game.prx"
mksfoex -d MEMSIZE=1 'WiiCompiled PSP - Banked Development' "$output/PARAM.SFO"
pack-pbp "$output/EBOOT.PBP" "$output/PARAM.SFO" NULL NULL NULL NULL NULL \
    "$output/wiicompiled_game.prx" NULL
