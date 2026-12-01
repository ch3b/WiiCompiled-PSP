#!/bin/sh
# Reuse the verified prepared-glyph translation and isolate the runtime A/B.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
base=${MKW_PSP_MENU_BASE:-build-psp/menu-glyph-runs}
template=${MKW_PSP_MENU_TEMPLATE:-$base/candidate}
out=${MKW_PSP_MENU_EXPERT_DIR:-build-psp/menu-expert-runtime}
mode=${MKW_PSP_MENU_EXPERT_MODE:-tls}
case "$out" in build-psp/*) ;; *) echo "Use an ignored build-psp directory" >&2; exit 2 ;; esac
test ! -e "$out" || { echo "$out already exists" >&2; exit 2; }
export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
export PATH="$PSPDEV/bin:$PATH"
sdk=$(psp-config --pspsdk-path)
textures=${MKW_PSP_MENU_EXPERT_TEXTURES:-0}
raster=${MKW_PSP_MENU_EXPERT_RASTER:-0}
variant_flags=
if [ "${MKW_PSP_SINGLE_GUEST_THREAD:-0}" = 1 ]; then
    variant_flags=-DMKW_PSP_SINGLE_GUEST_THREAD
    case "$mode" in
        tls|double|modeltls) echo "TLS wrappers require TLS storage" >&2; exit 2 ;;
    esac
fi
if [ "${MKW_PSP_PURE_GX_SETTERS:-0}" = 1 ]; then
    variant_flags="$variant_flags -DMKW_PSP_PURE_GX_SETTERS"
fi
if [ "${MKW_PSP_BIND_PAL_GX_SETTERS:-0}" = 1 ]; then
    variant_flags="$variant_flags -DMKW_PSP_BIND_PAL_GX_SETTERS"
fi
mkdir -p "$out/services"
for object in "$root/$base"/services/*.o; do
    case "${object##*/}" in psp_framebuffer.o|vi.o|psp_pad.o) continue ;; esac
    if [ "$textures" = 1 ] && [ "${object##*/}" = psp_gx_texture_binding.o ]; then continue; fi
    if [ "$raster" = 1 ] && [ "${object##*/}" = psp_gx_target.o ]; then continue; fi
    ln -s "$object" "$out/services/"
done
case "$mode" in
    timing|model) flags=; wraps= ;;
    tls|double|modeltls)
        flags=-DMKW_PSP_MENU_RUNTIME_PROBE
        wraps=,--wrap=__emutls_get_address
        if [ "$mode" = double ]; then
            flags="$flags -DMKW_PSP_COUNT_SOFT_DOUBLE"
            wraps="$wraps,--wrap=pthread_getspecific"
            for op in adddf3 subdf3 muldf3 divdf3 extendsfdf2 truncdfsf2; do
                wraps="$wraps,--wrap=__$op"
            done
        fi
        ;;
    *) echo "Expected timing, model, tls, double or modeltls" >&2; exit 2 ;;
esac
sources="psp_framebuffer hle/vi psp_pad"
case "$mode" in
    model) sources="$sources psp_menu_model_probe" ;;
    tls|double) sources="$sources psp_menu_runtime_probe" ;;
    modeltls) sources="$sources psp_menu_model_probe psp_menu_runtime_probe" ;;
esac
if [ "$textures" = 1 ]; then sources="$sources psp_gx_texture_binding"; fi
if [ "$raster" = 1 ]; then sources="$sources psp_gx_target"; fi
for source in $sources; do
    psp-g++ -std=c++20 -DMKW_PSP_RUNTIME -DMKW_PSP_QA_PERF -DMKW_PSP_QA_AUTOCONFIRM -DTARGET_PC $flags $variant_flags \
        -Os -ffunction-sections -fdata-sections -Iruntime/include -Iruntime/src \
        -Iruntime/src/platform/psp -Iruntime/src/hle/gx -Iaurora-main/include \
        -Iaurora-main/lib/gfx -Iruntime/third_party/toml11 -I"$sdk/include" -I. \
        -c "runtime/src/platform/psp/$source.cpp" -o "$out/services/${source##*/}.o"
done
export MKW_PSP_QA_PERF=1 MKW_PSP_COMPACT_BANK_RELOCS=1 MKW_PSP_MEM2_MIB=12
export MKW_PSP_STARTUP_SERVICES_DIR="$out/services" MKW_PSP_MENU_WRAP_FLAGS="$wraps"
export MKW_PSP_MENU_RESIDENT_LIST="${MKW_PSP_MENU_RESIDENT_LIST:-$base/link/resident-symbols.txt}"
objects="$base/objects"
if [ "$mode" = model ] || [ "$mode" = modeltls ]; then
    shard=$(rg -l '^#line 1 "func_8059F508.cpp"$' generated/build_shards/base_common)
    unit=${shard##*/}
    unit=${unit%.cpp}
    objects="$out/objects"
    mkdir "$objects"
    for object in "$root/$base"/objects/*.o; do
        case "${object##*/}" in game-translation.o|"$unit.o") continue ;; esac
        ln -s "$object" "$objects/"
    done
    python3 projects/psp/profile-scene-draw.py "$shard" "$objects/$unit.cpp" model-pass
    psp-g++ -std=c++20 -DMKW_PSP_RUNTIME $variant_flags -Os -fno-jump-tables -ffunction-sections \
        -fdata-sections -I"$sdk/include" -Iruntime/include -Igenerated -I. \
        -I"${shard%/*}" -c "$objects/$unit.cpp" -o "$objects/$unit.o"
    psp-ld -r -o "$objects/game-translation.o" "$objects"/*.o
fi
MKW_PSP_BANK_LAYOUT_DIR="$out/layout" MKW_PSP_TRANSLATED_DIR="$objects" \
    MKW_PSP_RESIDENT_DIR="$out/link" sh projects/psp/build-code-banks.sh
case "$mode" in
    model) runs="model-control no-models no-layout route-control route-model" ;;
    timing) runs="timing-control clock async batch ge-scanout" ;;
    tls) runs="control cpu all all333" ;;
    double) runs="double-control" ;;
    modeltls) runs="combined-control combined-model combined-layout combined-async" ;;
esac
if [ "$textures" = 1 ]; then runs="$runs atlas-control atlas-large"; fi
for run in $runs; do
    python3 projects/psp/stage-qa-build.py "$template" "$out/link" "$out/$run"
    touch "$out/$run/qa-native-glyph-runs" "$out/$run/qa-navigate-class"
    printf '48\n' > "$out/$run/qa-hold-section"
    case "$run" in
        cpu) printf '1\n' > "$out/$run/qa-fast-guest-tls" ;;
        all|all333) printf '7\n' > "$out/$run/qa-fast-guest-tls" ;;
    esac
    case "$run" in
        clock|all333) touch "$out/$run/qa-clock-333" ;;
        async) touch "$out/$run/qa-async-flip" ;;
        ge-scanout) touch "$out/$run/qa-ge-menu-scanout" ;;
        batch) touch "$out/$run/qa-batch-gx" ;;
        atlas-*)
            case "$mode" in
                tls|modeltls) printf '7\n' > "$out/$run/qa-fast-guest-tls" ;;
            esac
            touch "$out/$run/qa-clock-333"
            if [ "$run" = atlas-large ]; then touch "$out/$run/qa-menu-atlas-cache"; fi ;;
        no-models) touch "$out/$run/qa-bypass-class-models" ;;
        no-layout) touch "$out/$run/qa-bypass-class-layout" ;;
        route-*)
            touch "$out/$run/qa-continue-after-class"
            if [ -f "$out/$run/qa-auto-course-confirm" ]; then unlink "$out/$run/qa-auto-course-confirm"; fi
            if [ "$run" = route-model ]; then touch "$out/$run/qa-bypass-class-models"; fi ;;
        double-control) touch "$out/$run/qa-bench-guest-tls" ;;
        combined-*) printf '7\n' > "$out/$run/qa-fast-guest-tls"
            touch "$out/$run/qa-clock-333"
            case "$run" in
                combined-model) touch "$out/$run/qa-bypass-class-models" ;;
                combined-layout) touch "$out/$run/qa-bypass-class-models" "$out/$run/qa-bypass-class-layout" ;;
                combined-async) touch "$out/$run/qa-bypass-class-models" "$out/$run/qa-async-flip" ;;
            esac ;;

    esac
done
