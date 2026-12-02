#!/bin/bash
set -euo pipefail
export PSPDEV="$PWD/build-psp/pspdev" PATH="$PWD/build-psp/pspdev/bin:$PATH"
out=build-psp/physical-hardware
base="$out/shared-menu-transition-release"
dest="$out/$1"
mkdir -p "$dest"
manifest=(EBOOT.PBP StaticR.map StaticR.banks)
if [[ ${MKW_PSP_NATIVE_BOOT:-0} == 1 ]]; then
  for pack in cup driver kart licence mii start; do
    if [[ ! -s "$dest/$pack.ui" ]]; then
      printf 'Missing native menu pack %s\n' "$dest/$pack.ui" >&2
      exit 1
    fi
    manifest+=("$pack.ui")
  done
fi
cp "$base/"*.o "$base/"{roots.rsp,relink.sh,psp_gx_target.h} "$dest/"
python3 - "$base/gx.cpp" "$dest/gx.cpp" "$dest/relink.sh" <<'PY'
from pathlib import Path
import sys
source,out,link=map(Path,sys.argv[1:4])
s='#include "psp_native_cup_page.h"\n'+source.read_text()
marker='bool CopyDisplay(uint32_t guestAddress, unsigned width, unsigned height)'
assert s.count(marker)==1
s=s.replace(marker, '''namespace {
bool nativeCupFrame;
}
extern "C" uint8_t* PspNativeMenuVram()
{
    if (sceGeEdramGetSize() < kEnd + PspNativeMenu::kCupUiBytes) return nullptr;
    // The menu texture starts after all three color buffers and the GX depth buffer.
    const auto address = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
    return reinterpret_cast<uint8_t*>(address + kEnd);
}

extern "C" bool SubmitNativeMenu(std::span<const uint8_t> ui, PspNativeMenu::MenuScreen screen,
                                   const PspNativeMenu::CupPage& page, const char* engine, unsigned classOptions, const PspNativeMenu::MenuExtras& extras, uint32_t now, unsigned shade)
{
    // Class can submit before Driver first enables the shared scanout allocator.
    // Stop using the legacy fixed surface before it can become the front buffer.
    if (!everDirectCanvas) {
        if (!Finish()) return false;
        everDirectCanvas = true;
        canvasChosen = false;
    }
    PrepareDriverCanvas();
    if (!Start(22000)) return false;
    sceGuClearColor(0xff000000u);
    sceGuClear(GU_COLOR_BUFFER_BIT);
    const bool drawn = PspNativeMenu::DrawNativeMenu(ui, screen, page, engine, classOptions, extras, now) &&
                       PspNativeMenu::DrawNativeMenuFade(ui, shade);
    const bool finished = Finish();
    nativeCupFrame = drawn && finished;
    return nativeCupFrame;
}

'''+marker)
marker='    if (!Finish()) return false;\n    const auto rawCrop = ToScreen(copySource);'
assert s.count(marker)==1
s=s.replace(marker,'''    if (!Finish()) return false;
    if (nativeCupFrame) {
        nativeCupFrame = false;
        canvasChosen = false;
        const auto vram = reinterpret_cast<uintptr_t>(sceGeEdramGetAddr()) | 0x40000000u;
        PspStageDriverCanvas(guestAddress, reinterpret_cast<const uint32_t*>(vram + canvasOffset));
        return true;
    }
    const auto rawCrop = ToScreen(copySource);''')
out.write_text(s)
cmd=link.read_text()
marker='"$dest/psp_gx_target.o"'
cmd=cmd.replace(marker,marker+' "$dest/psp_native_cup_state.o" "$dest/psp_native_cup_page.o" "$dest/cup-bridge.o" "$dest/native-boot.o" "$dest/race-entry.o"')
link.write_text(cmd)
PY
psp-objcopy --redefine-sym PspOriginalGameSceneDraw=CupOriginalSceneDraw "$dest/driver-frame-phases.o"
psp-objcopy --redefine-sym PspOriginalSectionUpdate=CupOriginalSectionUpdate "$dest/driver-frame-phases.o"
cxx=(psp-g++ -std=c++20 -DMKW_PSP_RUNTIME -DTARGET_PC -O2 -ffp-contract=off -ffunction-sections -fdata-sections
  -DMKW_PSP_ORIGINAL_RACE_SOLO="${MKW_PSP_ORIGINAL_RACE_SOLO:-0}"
  -I"$out" -Igenerated -Iruntime/include -Iruntime/src -Iruntime/src/platform/psp -Iruntime/src/platform/psp/hle -Iruntime/src/hle/gx
  -Iaurora-main/include -Iaurora-main/lib/gfx -Iruntime/third_party/toml11 -I"$(psp-config --pspsdk-path)/include")
for name in psp_native_cup_state psp_native_cup_page; do
  "${cxx[@]}" -c "runtime/src/platform/psp/$name.cpp" -o "$dest/$name.o"
done
"${cxx[@]}" -DMKW_PSP_ORIGINAL_RACE_TRACE="${MKW_PSP_ORIGINAL_RACE_TRACE:-0}" \
  -c projects/psp/native-menu/cup-bridge.cpp -o "$dest/cup-bridge.o"
"${cxx[@]}" -DMKW_PSP_DIRECT_RACE="${MKW_PSP_DIRECT_RACE:-0}" \
  -c projects/psp/native-menu/race-entry.cpp -o "$dest/race-entry.o"
if [[ ${MKW_PSP_RACE_MEM2_12M:-0} == 1 ]]; then
  memory_cxx=(psp-g++ -std=c++20 -DMKW_PSP_RUNTIME -DMKW_PSP_BOOT_SAMPLER -DTARGET_PC
    -Os -ffunction-sections -fdata-sections -Iruntime/include -Iruntime/src
    -I"$(psp-config --pspsdk-path)/include" -Iruntime/third_party/toml11 -I.)
  "${memory_cxx[@]}" -DMKW_PSP_MEM2_MIB=10 -DMKW_PSP_MEM2_EXTRA_KIB=512 \
    -c runtime/src/memory.cpp -o "$dest/memory-10.5.o"
  "${memory_cxx[@]}" -DMKW_PSP_MEM2_MIB=12 -DMKW_PSP_MEM2_EXTRA_KIB=0 \
    -c runtime/src/memory.cpp -o "$dest/memory-12.o"
  section=.text._ZN6Memory6Config11WiiDefaultsEv
  psp-objcopy --dump-section "$section=$dest/defaults-archived.bin" "$dest/memory.o"
  psp-objcopy --dump-section "$section=$dest/defaults-10.5.bin" "$dest/memory-10.5.o"
  psp-objcopy --dump-section "$section=$dest/defaults-12.bin" "$dest/memory-12.o"
  cmp "$dest/defaults-archived.bin" "$dest/defaults-10.5.bin"
  # Keep the archived object's relocations when replacing the one function.
  python3 - "$dest" <<'PYMEM'
from pathlib import Path
import sys
folder = Path(sys.argv[1])
obj = folder / "memory.o"
image = obj.read_bytes()
original = (folder / "defaults-archived.bin").read_bytes()
replacement = (folder / "defaults-12.bin").read_bytes()
offset = image.find(original)
if len(original) != len(replacement) or offset < 0 or image.find(original, offset + 1) >= 0:
    raise SystemExit("Unexpected Memory::Config::WiiDefaults in archived PSP object")
obj.write_bytes(image[:offset] + replacement + image[offset + len(original):])
PYMEM
  "${memory_cxx[@]}" -DMKW_PSP_MEM2_MIB=12 -DMKW_PSP_MEM2_EXTRA_KIB=0 \
    -c runtime/src/platform/psp/psp_guest_memory.cpp -o "$dest/psp_guest_memory.o"
fi
"${cxx[@]}" -c "$dest/gx.cpp" -o "$dest/psp_gx_target.o"
"${cxx[@]}" -DMKW_PSP_NATIVE_BOOT="${MKW_PSP_NATIVE_BOOT:-0}" \
  -c projects/psp/native-menu/native-boot.cpp -o "$dest/native-boot.o"
psp-objcopy --redefine-sym PspOriginalMain=PspMenuBoot "$base/home-exit.o" "$dest/home-exit.o"
sh "$dest/relink.sh" "$1"
(cd "$dest" && shasum -a 256 "${manifest[@]}" > package.sha256)
