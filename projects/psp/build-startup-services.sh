#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
if ! command -v psp-g++ >/dev/null 2>&1; then
    export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
    export PATH="$PSPDEV/bin:$PATH"
fi
cd "$root"
output=${MKW_PSP_STARTUP_SERVICES_DIR:-build-psp/startup-services}
sdk_include="$(psp-config --pspsdk-path)/include"
mkdir -p "$output"
set_sampler=
if [ "${MKW_PSP_BOOT_SAMPLER:-0}" = 1 ]; then set_sampler=-DMKW_PSP_BOOT_SAMPLER; fi
set_trace=
if [ "${MKW_PSP_BOOT_TRACE:-0}" = 1 ]; then set_trace=-DMKW_PSP_BOOT_TRACE; fi
set_qa_autoconfirm=
if [ "${MKW_PSP_QA_AUTOCONFIRM:-0}" = 1 ]; then set_qa_autoconfirm=-DMKW_PSP_QA_AUTOCONFIRM; fi
set_qa_perf=
if [ "${MKW_PSP_QA_PERF:-0}" = 1 ]; then set_qa_perf=-DMKW_PSP_QA_PERF; fi
variant_flags=
if [ "${MKW_PSP_SINGLE_GUEST_THREAD:-0}" = 1 ]; then variant_flags=-DMKW_PSP_SINGLE_GUEST_THREAD; fi
if [ "${MKW_PSP_COUNT_DISPATCH:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_COUNT_DISPATCH"; fi
if [ "${MKW_PSP_BIND_PAL_GX_SETTERS:-0}" = 1 ]; then variant_flags="$variant_flags -DMKW_PSP_BIND_PAL_GX_SETTERS"; fi
set -- runtime/src/platform/psp/psp_game_boot.cpp runtime/src/platform/psp/psp_runtime_diagnostics.cpp runtime/src/product/base_product.cpp \
    runtime/src/abi_bridge.cpp runtime/src/ppc_helpers.cpp runtime/src/ppc_quantized.cpp \
    runtime/src/fpu_helpers.cpp runtime/src/memory.cpp runtime/src/platform/psp/psp_guest_memory.cpp \
    runtime/src/recomp_mod_loader.cpp runtime/src/platform/psp/psp_low_memory.cpp \
    runtime/src/host_context.cpp runtime/src/fiber_manager.cpp runtime/src/platform/psp/hle/vi.cpp \
    runtime/src/platform/psp/hle/pad.cpp runtime/src/platform/psp/psp_pad.cpp \
    runtime/src/platform/psp/psp_wpad_hle.cpp runtime/src/platform/psp/psp_kpad_hle.cpp runtime/src/platform/psp/psp_wii_remote.cpp \
    runtime/src/platform/psp/psp_framebuffer.cpp \
    runtime/src/platform/psp/hle/dvd.cpp runtime/src/hle/storage/riivolution.cpp \
    runtime/third_party/pugixml/pugixml.cpp \
    runtime/src/platform/psp/hle/gx_fifo.cpp runtime/src/platform/psp/hle/gx_stubs.cpp runtime/src/platform/psp/hle/gx_init.cpp runtime/src/platform/psp/hle/gx_lighting.cpp runtime/src/platform/psp/hle/gx_indirect.cpp runtime/src/platform/psp/hle/gx_tev.cpp runtime/src/platform/psp/hle/gx_egg.cpp \
    runtime/src/platform/psp/hle/gx_vertex.cpp runtime/src/platform/psp/hle/gx_dl.cpp \
    runtime/src/platform/psp/hle/gx_pixel.cpp runtime/src/platform/psp/hle/gx_transform.cpp runtime/src/platform/psp/hle/gx_utils.cpp \
    runtime/src/platform/psp/hle/gx_copy.cpp runtime/src/platform/psp/efb_ram_encoder.cpp runtime/src/platform/psp/psp_gx_target.cpp \
    runtime/src/platform/psp/psp_gx_vertices.cpp runtime/src/platform/psp/psp_gx_texture.cpp \
    runtime/src/platform/psp/psp_gx_texture_binding.cpp runtime/src/platform/psp/psp_gx_texture_hle.cpp runtime/src/platform/psp/hle/gx_objects.cpp \
    runtime/src/platform/psp/hle/gx_frame.cpp runtime/src/hle/c_stdio.cpp runtime/src/hle/task_thread.cpp runtime/src/hle/egg_decomp.cpp runtime/src/platform/psp/hle/strap_scene.cpp runtime/src/hle/sc.cpp runtime/src/hle/esp.cpp
set -- "$@" runtime/src/platform/psp/psp_audio_backend.cpp runtime/src/music_attenuation.cpp \
    runtime/src/platform/psp/psp_network_offline.cpp runtime/src/guest_region.cpp \
    runtime/game/runtime_config_values.cpp runtime/src/hle/hollywood_gpio.cpp \
    runtime/src/hle/storage/nand_callbacks.cpp
for name in api fs isfs async; do
    set -- "$@" "runtime/src/hle/storage/nand_$name.cpp"
done
for name in audio ax_effects ax_memory ax_mix; do
    set -- "$@" "runtime/src/hle/audio/$name.cpp"
done
for name in init interrupt time cache context report reset scheduler sleep thread message alarm; do
    set -- "$@" "runtime/src/hle/os/os_$name.cpp"
done
for source in "$@"; do
    name=${source##*/}
    standard=c++20
    if [ "$name" = nand_async.cpp ]; then standard=gnu++20; fi
    psp-g++ "-std=$standard" -DMKW_PSP_RUNTIME $variant_flags $set_trace $set_sampler $set_qa_autoconfirm $set_qa_perf -DTARGET_PC -Os -ffunction-sections -fdata-sections \
        -Iruntime/include -Iruntime/src -Iruntime/src/platform/psp -Iruntime/src/hle/gx -Iaurora-main/include -Iaurora-main/lib/gfx -I"$sdk_include" -Iruntime/third_party/toml11 -Iruntime/third_party/pugixml -I. \
        -c "$source" -o "$output/${name%.cpp}.o"
done
psp-gcc $set_sampler -c runtime/src/platform/psp/co_switch.S -o "$output/co_switch.o"
if [ "${MKW_PSP_SKIP_STARTUP_PARTIAL:-0}" = 1 ]; then exit 0; fi
psp-ld -r -o build-psp/startup-services-partial.o \
    build-psp/translated-size-objects/game-translation.o "$output"/*.o
psp-nm -uC build-psp/startup-services-partial.o > build-psp/startup-services-unresolved.txt
