#!/bin/bash
set -euo pipefail
if [[ $# != 2 ]]; then
  printf 'Usage: %s beginner_course.szs output-directory\n' "$0" >&2
  exit 2
fi
source_dir=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$source_dir/../../.." && pwd)
export PSPDEV="${PSPDEV:-$root/build-psp/pspdev}"
export PATH="$PSPDEV/bin:$PATH"
mkdir -p "$2"
dest=$(cd "$2" && pwd)
"${CXX:-c++}" -std=c++20 -O2 -I"$root/runtime/src/platform/psp" \
  -I"$root/runtime/include" -I"$root/aurora-main/include" \
  "$source_dir/decode-texture.cpp" "$root/runtime/src/platform/psp/psp_gx_texture.cpp" \
  -o "$dest/decode-texture"
"${PYTHON:-python3}" "$source_dir/pack-course.py" "$1" "$dest/decode-texture" "$dest/course.psp"
psp-g++ -std=c++20 -O2 -Wall -Wextra -I"$(psp-config --pspsdk-path)/include" -c "$source_dir/preview.cpp" -o "$dest/preview.o"
make -C "$dest" -f "$root/projects/psp/Makefile" TARGET=course-preview OBJS=preview.o \
  'PSP_EBOOT_TITLE=WiiCompiled PSP - Luigi Circuit Preview' \
  'LIBS=-lpspgum -lpspgu -lpspvfpu -lpspdisplay -lpspge -lpspctrl -lm -lstdc++'
(cd "$dest" && shasum -a 256 EBOOT.PBP course.psp > package.sha256)
