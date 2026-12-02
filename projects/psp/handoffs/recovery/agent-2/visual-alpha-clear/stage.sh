#!/bin/bash
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
workspace=$(git rev-parse --show-toplevel)
src="$workspace/projects/psp/native-course"
kinoko="$workspace/build-psp/items/indexed-clear/pow-source.MEvWkU/integration"
assets="$kinoko/qa"
sdk=/Users/cameronhb/Developer/Wiicompiled/build-psp/phase2-coordination/toolchains/v20261202/pspdev
export PSPDEV="$sdk"
export PATH="$sdk/bin:$PATH"
platform="$workspace/runtime/src/platform/psp"
host="$workspace/build-psp/items"
output="$here/qa"
mkdir -p "$output"
python3 - "$src" "$here" <<'PY'
from pathlib import Path
import sys
src,here=map(Path,sys.argv[1:])
header=(src/'grand-prix-items.h').read_text()
header=header.replace('#include "pow-sequence.h"','#include "pow-sequence.h"\n#include "banana-race.h"')
header=header.replace('    unsigned Tick() const', '    unsigned BananaModels(std::span<BananaVisual::Instance> models) const { return bananas_.Models(models); }\n    unsigned Tick() const')
header=header.replace('    PowSequence pow_;','    PowSequence pow_;\n    Banana::RaceActors bananas_;\n    bool qaBanana_{};')
(here/'grand-prix-items.h').write_text(header)
code=(src/'grand-prix-items.cpp').read_text()
code=code.replace('constexpr unsigned Mushroom =', 'constexpr unsigned BananaItem = 2;\nconstexpr unsigned Mushroom =', 1)
code=code.replace('    ++frame_;\n    AdvanceBoxes();','''    ++frame_;
    AdvanceBoxes();
    bananas_.StepActors(raceMs);
    bananas_.StepOwner(kart,0,raceMs);''',1)
code=code.replace('    if (rival) UpdateSlot(*rival,','    if (rival) bananas_.StepOwner(*rival,1,raceMs);\n    if (rival) UpdateSlot(*rival,',1)
code=code.replace('    const bool lightningUsed = accepted', '''    if (accepted && slot.held == BananaItem && bananas_.Attach(kart,index,raceMs)) {
        slot = {};
    }
    const bool lightningUsed = accepted''',1)
code=code.replace('    auto value = rng.getU32(total);','    auto value = rng.getU32(total);\n    if (!tableIndex && qaBanana_) return BananaItem;',1)
code=code.replace('    countSlot(player_, 0);','    heldUnits[BananaItem] += bananas_.ActiveCount();\n    countSlot(player_, 0);',1)
code=code.replace('bool GrandPrixItems::Load()\n{','''bool GrandPrixItems::Load()
{
    if (auto* fixture = std::fopen("qa-first-banana", "rb")) {
        std::fclose(fixture);
        qaBanana_ = true;
    }
    Banana::SineTable table{};
    if (auto* sine = std::fopen("item-sine.bin", "rb")) {
        for (auto& row : table) {
            for (auto* component : {&row.sine,&row.cosine,&row.sineDelta,&row.cosineDelta}) {
                uint8_t bytes[4]{};
                if (std::fread(bytes,1,4,sine)!=4) { std::fclose(sine); return false; }
                *component=std::bit_cast<float>((uint32_t(bytes[0])<<24)|(uint32_t(bytes[1])<<16)|
                                                (uint32_t(bytes[2])<<8)|uint32_t(bytes[3]));
            }
        }
        std::fclose(sine);
        bananas_.LoadSine(table);
    } else {
        return false;
    }''',1)
assert 'std::fopen("qa-first-banana"' in code and 'bananas_.Attach' in code
(here/'grand-prix-items.cpp').write_text(code)
(here/'kinoko-drive.h').write_text((src/'kinoko-drive.h').read_text())
(here/'kinoko-drive.cpp').write_text((src/'kinoko-drive.cpp').read_text())
preview=(src/'preview.cpp').read_text()
loop='        while (accumulated >= StepDenominator) {'
step='            driving.Step(input);'
preview=preview.replace(loop,'        const auto liveItemButton = input.Buttons & (PSP_CTRL_TRIANGLE | PSP_CTRL_LTRIGGER);\n        const auto liveItemStickY = input.Ly;\n'+loop,1)
preview=preview.replace(step,'            input.Buttons |= liveItemButton;\n            input.Ly = liveItemStickY;\n'+step,1)
assert preview.count('liveItemButton')==2
preview=preview.replace('    const auto vramSize = sceGeEdramGetSize();',
    '''    const auto vramSize = sceGeEdramGetSize();
    static BananaVisual::Model bananaModel;
    const bool bananaArt = driving.GrandPrix() && bananaModel.Load() &&
        vramSize > textureAt + BananaVisual::ScratchBytes;
    const unsigned bananaScratch = vramSize - BananaVisual::ScratchBytes;
    const unsigned raceTextureBytes = bananaArt ? bananaScratch : vramSize;
    bool loggedBananaDraw = false;''',1)
preview=preview.replace('if (textureAt + bytes > vramSize)', 'if (textureAt + bytes > raceTextureBytes)',1)
preview=preview.replace('        const bool endMenu = results', '''        if (bananaArt) {
            std::array<BananaVisual::Instance,BananaVisual::MaxInstances> bananaPoses{};
            const auto count = items.BananaModels(bananaPoses);
            unsigned visible = 0;
            for (unsigned i=0; i<count; ++i) {
                const auto& pose=bananaPoses[i];
                Batch bounds{};
                bounds.center[0]=pose.position.x;
                bounds.center[1]=pose.position.y;
                bounds.center[2]=pose.position.z;
                bounds.radius=bananaModel.Radius()*pose.scale;
                if (frustum.Includes(bounds)) bananaPoses[visible++]=pose;
            }
            const auto drawn = bananaModel.Draw(std::span(bananaPoses).first(visible),frustum.right,
                                                frustum.up,bananaScratch,drawBuffer,vram);
            triangles += drawn*BananaVisual::BodyVertices/3;
            if (drawn && !loggedBananaDraw) {
                loggedBananaDraw=true;
                RaceLog("item-banana-draw models=%u race_ms=%u\\n",drawn,driving.RaceTimeMs());
            }
        }
        const bool endMenu = results''',1)
assert 'bananaModel.Draw' in preview
(here/'preview.cpp').write_text(preview)
(here/'drive-main.cpp').write_text((src/'drive-main.cpp').read_text())
PY
items_root="$here/../.."
support="$here/../flight-reference/road-landing/native-course"
flags=(-std=c++23 -O2 -ffp-contract=off -fno-rtti -fshort-wchar -DREVOLUTION -DMKW_PSP_NATIVE_DRIVE=1
  -DMKW_PSP_NATIVE_BOOT=1 -DMKW_PSP_KINOKO=1 -DMKW_PSP_KART_BANK=1 -DMKW_PSP_RACE_BENCH=1
  -I"$here" -I"$src" -I"$platform" -I"$(psp-config --pspsdk-path)/include"
  -I"$support" -I"$here/../flight-reference" -I"$here/../flight-reference/road-landing"
  -isystem "$kinoko/kinoko/source" -isystem "$kinoko/kinoko/include"
  -I"$kinoko/kinoko/source/game/field")
setfiles=(EBOOT.PBP item-sine.bin banana.psp)
cp "$here/../authored-render/banana.psp" "$output/banana.psp"
tail -c 4096 "$host/source-fx/sphere-motion.k8kzMR/pickup.ef" > "$output/item-sine.bin"
while read -r checksum path; do
  [[ $path != EBOOT.PBP ]] || continue
  mkdir -p "$output/$(dirname "$path")"
  cp "$assets/$path" "$output/$path"
  printf '%s  %s\n' "$checksum" "$path" | (cd "$output" && shasum -c -)
  setfiles+=("$path")
done <"$assets/package.sha256"

objects=()
for file in "$here/drive-main.cpp" "$here/preview.cpp" "$here/kinoko-drive.cpp" "$here/grand-prix-items.cpp" \
    "$support/game/field/CollisionDirector.cc" "$src/../native-menu/native-boot.cpp" \
    "$platform/psp_native_cup_state.cpp" "$platform/psp_native_cup_page.cpp"; do
    target=$(basename "${file%.*}").o
    psp-g++ "${flags[@]}" -c "$file" -o "$output/$target"
    objects+=("$target")
done
make -C "$output" -f "$workspace/projects/psp/Makefile" TARGET=luigi-drive "OBJS=${objects[*]}" \
  "PSP_EBOOT_TITLE=WiiCompiled PSP - Banana Race" \
  "LIBS=$kinoko/allegrex/liblibkinoko.a -lpspgum -lpspgu -lpspvfpu -lpspdisplay -lpspge -lpspctrl -lpsppower -lstdc++ -lm"
(cd "$output" && shasum -a 256 "${setfiles[@]}" > package.sha256 && shasum -c package.sha256)
