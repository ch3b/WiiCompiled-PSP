#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")" && pwd)
consolidated=/Users/cameronhb/.codex/worktrees/psp-consolidated/Wiicompiled/build-psp/consolidated
release="$consolidated/preview-32914029-release"
kinoko="$consolidated/farm-d314f722-proof/kinoko"
lib="$consolidated/pow-011cb66/kinoko-build/liblibkinoko.a"
export PSPDEV=/Users/cameronhb/Developer/Wiicompiled/build-psp/phase2-coordination/toolchains/v20261202/pspdev
export PATH="$PSPDEV/bin:$PATH"
host_package=/Users/cameronhb/.codex/worktrees/psp-upstream/Wiicompiled/build-psp/physical-hardware/psplink/host-share/combined-actors-32914029
cmp "$release/luigi-drive.prx" "$host_package/luigi-drive.prx"
(cd "$release" && shasum -a 256 -c package.sha256)
platform="$root/source/runtime/src/platform/psp"
dest="$root/package"
mkdir -p "$dest"
for obj in drive-main preview kinoko-drive grand-prix-items farm-actors psp_native_cup_state psp_native_cup_page; do
  cp -p "$release/$obj.o" "$dest/$obj.o"
done
psp-g++ -std=c++23 -O2 -Wall -Wextra -Werror -fshort-wchar -DREVOLUTION   -DMKW_PSP_NATIVE_BOOT=1 -DMKW_PSP_NATIVE_DRIVE=1 -DMKW_PSP_KINOKO=1 -DMKW_PSP_KART_BANK=1 -DMKW_PSP_FARM_ACTORS=1   -I"$platform" -I"$(psp-config --pspsdk-path)/include" -isystem "$kinoko/include" -isystem "$kinoko/source"   -c "$root/source/projects/psp/native-menu/native-boot.cpp" -o "$dest/native-boot.o"
cd "$dest"
make -f "$root/source/projects/psp/Makefile" TARGET=luigi-drive   "OBJS=drive-main.o preview.o kinoko-drive.o grand-prix-items.o farm-actors.o native-boot.o psp_native_cup_state.o psp_native_cup_page.o"   "PSP_EBOOT_TITLE=WiiCompiled PSP" "LIBS=$lib -lpspgum -lpspgu -lpspvfpu -lpspdisplay -lpspge -lpspctrl -lpsppower -lstdc++ -lm"
python3 - "$release" "$host_package" "$dest" <<'PY'
import hashlib, shutil, struct, sys
from pathlib import Path
release, host, dest = map(Path, sys.argv[1:])
def digest(file):
    with file.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()
def rows(path):
    return [line.split(maxsplit=1) for line in path.read_text().splitlines()]
release_manifest=rows(release/"package.sha256")
host_manifest=rows(host/"package.sha256")
assert dict((name, sha) for sha,name in release_manifest[1:]) == dict((name,sha) for sha,name in host_manifest[1:])
for sha, name in release_manifest:
    if name == "EBOOT.PBP":
        continue
    target = dest/name
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(release/name,target)
    assert digest(target)==sha
pbp=(dest/"EBOOT.PBP").read_bytes()
start,end=struct.unpack_from("<II",pbp,32)
assert pbp[start:end]==(dest/"luigi-drive.prx").read_bytes()
files=["EBOOT.PBP", "luigi-drive.prx"]+[name for _,name in release_manifest if name!="EBOOT.PBP"]
(dest/"package.sha256").write_text("\n".join(f"{digest(dest/name)}  {name}" for name in files)+"\n")
PY
shasum -a 256 -c package.sha256
shasum -a 256 EBOOT.PBP luigi-drive.prx package.sha256
